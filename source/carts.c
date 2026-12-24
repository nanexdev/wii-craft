/* EntityMinecart, ItemMinecart, ModelMinecart and RenderMinecart of 1.7.10. Positions are the vanilla entity's: on a flat rail the centre is half a block up. */
#include "carts.h"
#include "blockdata.h"
#include "blocks.h"
#include "boats.h"
#include "container.h"
#include "effects.h"
#include "gameplay.h"
#include "items.h"
#include "lighting.h"
#include "mobs.h"
#include "mob_models.h"
#include "particles.h"
#include "projectiles.h"
#include "rails.h"
#include "redstone.h"
#include "render.h"
#include "sd_assets.h"
#include "sound.h"
#include "state.h"
#include "survival.h"
#include "world.h"
#include "world_edit.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CART_HALF 0.49f
#define CART_HEIGHT 0.7f
#define CART_Y_OFFSET 0.35f
#define CART_REACH 4.5f
#define CART_MAX_SPEED 0.4f
#define CART_SEAT_EYE 0.82f /* rider's eye above the cart's position */
#define CART_TILE_X (-1999999000) /* a container cart's slots are a block entity nowhere in the world */

typedef struct {
	u8 active, on_ground, kind;
	f32 x, y, z, vx, vy, vz;
	f32 old_x, old_y, old_z, old_yaw, yaw, tilt;
	f32 push_x, push_z, damage, hit_time, fall;
	int fuel, fuse, rock_dir;
	int mob, bumped; /* 1 + the mob in it; whether a wall stopped it this tick */
	TileEntity tile;
} Cart;

static Cart carts[CART_MAX];
static void drawn_position(const Cart *c, f32 *x, f32 *y, f32 *z, f32 *heading);
static int ridden = -1;
static f32 tick_part;
static u32 cart_ticks;
static TPLFile cart_tpl;
static GXTexObj cart_tex;

static const u16 cart_items[5] = { ITEM_MINECART, ITEM_CHEST_MINECART, ITEM_FURNACE_MINECART, ITEM_TNT_MINECART, ITEM_HOPPER_MINECART };

int carts_load_textures(void)
{
	if (!sd_asset_open_tpl(&cart_tpl, "minecart.tpl", NULL)) return 0;
	if (TPL_GetTexture(&cart_tpl, 0, &cart_tex) < 0) return 0;
	GX_InitTexObjFilterMode(&cart_tex, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&cart_tex, GX_CLAMP, GX_CLAMP);
	return 1;
}

void carts_reset(void)
{
	memset(carts, 0, sizeof carts);
	ridden = -1;
	tick_part = 0.0f;
}

int carts_riding(void) { return ridden >= 0; }
void carts_leave(void) { ridden = -1; }

static Cart *add_cart(int kind, f32 x, f32 y, f32 z)
{
	int i;
	for (i = 0; i < CART_MAX; ++i) {
		Cart *c = &carts[i];
		if (c->active) continue;
		memset(c, 0, sizeof *c);
		c->active = 1;
		c->kind = (u8)kind;
		c->x = c->old_x = x;
		c->y = c->old_y = y;
		c->z = c->old_z = z;
		c->fuse = -1;
		c->rock_dir = 1;
		c->tile.used = 1;
		c->tile.type = kind == CART_HOPPER ? TILE_HOPPER : TILE_CHEST;
		c->tile.x = c->tile.z = CART_TILE_X - i;
		return c;
	}
	return NULL;
}

/* A chest cart a structure left on its rail, filled. Returns 0 when there is no room for one more cart. */
int carts_add_chest(f32 x, f32 y, f32 z, int shape, const ItemStack slots[27])
{
	Cart *c = add_cart(CART_CHEST, x, y, z);
	if (!c) return 0;
	c->yaw = c->old_yaw = shape == 1 ? PI * 0.5f : 0.0f;
	if (slots) memcpy(c->tile.slots, slots, 27 * sizeof *slots);
	return 1;
}

int carts_room(void)
{
	int i;
	for (i = 0; i < CART_MAX; ++i)
		if (!carts[i].active) return 1;
	return 0;
}

static int slot_count(const Cart *c) { return c->kind == CART_CHEST ? 27 : c->kind == CART_HOPPER ? 5 : 0; }

static int cell_has(const Cart *c, int x, int y, int z) { return c->active && floor_to_int(c->x) == x && floor_to_int(c->z) == z && (floor_to_int(c->y) == y || floor_to_int(c->y) == y + 1); }

int carts_on(int x, int y, int z)
{
	int i;
	for (i = 0; i < CART_MAX; ++i)
		if (cell_has(&carts[i], x, y, z)) return 1;
	return 0;
}

/* Container.calcRedstoneFromInventory */
static int signal_of(const Cart *c)
{
	int i, n = slot_count(c), used = 0;
	f32 fill = 0.0f;
	for (i = 0; i < n; ++i) {
		const ItemStack *s = &c->tile.slots[i];
		if (!s->count) continue;
		fill += (f32)s->count / (f32)item_stack_max(s->item);
		++used;
	}
	return n ? (int)floorf(fill / (f32)n * 14.0f) + (used > 0) : 0;
}

int carts_reading(int x, int y, int z)
{
	int i;
	for (i = 0; i < CART_MAX; ++i)
		if (slot_count(&carts[i]) && cell_has(&carts[i], x, y, z)) return signal_of(&carts[i]);
	return 0;
}

static int blocked(f32 x, f32 y, f32 z)
{
	const f32 e = 0.001f;
	f32 bottom = y - CART_Y_OFFSET;
	int ix, iy, iz;
	for (ix = floor_to_int(x - CART_HALF + e); ix <= floor_to_int(x + CART_HALF - e); ++ix)
		for (iy = floor_to_int(bottom + e); iy <= floor_to_int(bottom + CART_HEIGHT - e); ++iy)
			for (iz = floor_to_int(z - CART_HALF + e); iz <= floor_to_int(z + CART_HALF - e); ++iz)
				if (is_solid(block_at(ix, iy, iz)) || block_model_hits(ix, iy, iz, x, bottom, z, CART_HALF, CART_HEIGHT)) return 1;
	return 0;
}

/* Moves one axis in small steps, stopping short of the first block. Returns 1 when it was stopped. */
static int move_axis(Cart *c, f32 *at, f32 distance)
{
	while (distance != 0.0f) {
		f32 step = distance > 0.1f ? 0.1f : distance < -0.1f ? -0.1f : distance, start = *at;
		*at = start + step;
		if (blocked(c->x, c->y, c->z)) {
			*at = start;
			return 1;
		}
		distance -= step;
	}
	return 0;
}

static void drop_contents(Cart *c)
{
	int i, n = slot_count(c);
	for (i = 0; i < n; ++i) {
		ItemStack *s = &c->tile.slots[i];
		if (s->count) spawn_entity_item(c->x, c->y, c->z, s->item, s->count);
		s->count = 0;
	}
}

static void blow_up(int index, f32 speed);

/* EntityMinecart.killMinecart: the cart and what it carried come away separately. */
static void break_cart(int index)
{
	Cart *c = &carts[index];
	if (c->kind == CART_TNT && c->vx * c->vx + c->vz * c->vz >= 0.01f) c->fuse = 1; /* struck on the move it goes off */
	static const u16 cargo[5] = { BLOCK_AIR, BLOCK_CHEST, BLOCK_FURNACE, BLOCK_TNT, 0 };
	if (survival_active) {
		spawn_entity_item(c->x, c->y, c->z, ITEM_MINECART, 1);
		if (c->kind == CART_HOPPER) spawn_entity_item(c->x, c->y, c->z, BLOCK_HOPPER, 1);
		else if (cargo[c->kind] != BLOCK_AIR) spawn_entity_item(c->x, c->y, c->z, cargo[c->kind], 1);
	}
	drop_contents(c); /* in creative too: setDead spills it */
	if (c->fuse == 1) blow_up(index, sqrtf(c->vx * c->vx + c->vz * c->vz));
	c->active = 0;
	if (ridden == index) carts_dismount();
}

/* EntityMinecartTNT.explodeCart */
static void blow_up(int index, f32 speed)
{
	Cart *c = &carts[index];
	if (speed > 5.0f) speed = 5.0f;
	drop_contents(c);
	c->active = 0;
	if (ridden == index) ridden = -1;
	explosion(c->x, c->y, c->z, 4.0f + (f32)(rand() & 0x7FFF) / 32768.0f * 1.5f * speed);
}

/* EntityMinecart.func_70489_a: where on the rail a point is. Returns 0 when there is no rail there. */
static int rail_point(f32 px, f32 py, f32 pz, f32 out[3])
{
	int i = floor_to_int(px), j = floor_to_int(py), k = floor_to_int(pz), shape, ax, ay, az, bx, by, bz;
	f32 x0, y0, z0, dx, dy, dz, t;
	if (is_rail(block_at(i, j - 1, k))) --j;
	if (!is_rail(block_at(i, j, k))) return 0;
	shape = rail_shape(i, j, k);
	rail_end(shape, 0, &ax, &ay, &az);
	rail_end(shape, 1, &bx, &by, &bz);
	x0 = i + 0.5f + ax * 0.5f; y0 = j + 0.5f + ay * 0.5f; z0 = k + 0.5f + az * 0.5f;
	dx = i + 0.5f + bx * 0.5f - x0; dy = (j + 0.5f + by * 0.5f - y0) * 2.0f; dz = k + 0.5f + bz * 0.5f - z0;
	if (dx == 0.0f) t = pz - (f32)k;
	else if (dz == 0.0f) t = px - (f32)i;
	else t = ((px - x0) * dx + (pz - z0) * dz) * 2.0f;
	out[0] = x0 + dx * t;
	out[1] = y0 + dy * t;
	out[2] = z0 + dz * t;
	if (dy < 0.0f) out[1] += 1.0f;
	if (dy > 0.0f) out[1] += 0.5f;
	return 1;
}

/* applyDrag, as each kind has it */
static void drag(Cart *c, int index)
{
	f32 f;
	if (c->kind == CART_CHEST || c->kind == CART_HOPPER) {
		f = 0.98f + (f32)(15 - signal_of(c)) * 0.001f;
	} else {
		if (c->kind == CART_FURNACE) {
			f32 d = c->push_x * c->push_x + c->push_z * c->push_z;
			if (d > 1.0e-4f) {
				d = sqrtf(d);
				c->push_x /= d;
				c->push_z /= d;
				c->vx = c->vx * 0.8f + c->push_x * 0.05f;
				c->vz = c->vz * 0.8f + c->push_z * 0.05f;
			} else {
				c->vx *= 0.98f;
				c->vz *= 0.98f;
			}
		}
		f = ridden == index || c->mob ? 0.997f : 0.96f;
	}
	c->vx *= f;
	c->vy = 0.0f;
	c->vz *= f;
}

/* EntityMinecart.func_145821_a, the rail at i, j, k */
static void move_along(Cart *c, int index, int i, int j, int k, f32 forward)
{
	int block = block_at(i, j, k), shape = rail_shape(i, j, k), on = (bdata_get(i, j, k) & RAIL_POWERED) != 0;
	int boost = block == BLOCK_POWERED_RAIL && on, brake = block == BLOCK_POWERED_RAIL && !on;
	int ax, ay, az, bx, by, bz;
	f32 before[3], after[3], dx, dz, length, along, speed, x0, z0, t, mx, mz, y;
	int had = rail_point(c->x, c->y, c->z, before);
	c->fall = 0.0f;
	y = (f32)j;
	if (shape >= 2 && shape <= 5) y = (f32)(j + 1);
	if (shape == 2) c->vx -= 0.0078125f;
	if (shape == 3) c->vx += 0.0078125f;
	if (shape == 4) c->vz += 0.0078125f;
	if (shape == 5) c->vz -= 0.0078125f;
	rail_end(shape, 0, &ax, &ay, &az);
	rail_end(shape, 1, &bx, &by, &bz);
	dx = (f32)(bx - ax);
	dz = (f32)(bz - az);
	length = sqrtf(dx * dx + dz * dz);
	along = c->vx * dx + c->vz * dz;
	if (along < 0.0f) { dx = -dx; dz = -dz; }
	speed = sqrtf(c->vx * c->vx + c->vz * c->vz);
	if (speed > 2.0f) speed = 2.0f;
	c->vx = speed * dx / length;
	c->vz = speed * dz / length;
	/* a rider pressing forward gets a standing cart going */
	if (ridden == index && forward > 0.0f && c->vx * c->vx + c->vz * c->vz < 0.01f) {
		c->vx += sinf(yaw) * 0.1f;
		c->vz += cosf(yaw) * 0.1f;
		brake = 0;
	}
	if (brake) {
		if (sqrtf(c->vx * c->vx + c->vz * c->vz) < 0.03f) c->vx = c->vy = c->vz = 0.0f;
		else { c->vx *= 0.5f; c->vy = 0.0f; c->vz *= 0.5f; }
	}
	x0 = i + 0.5f + ax * 0.5f;
	z0 = k + 0.5f + az * 0.5f;
	dx = i + 0.5f + bx * 0.5f - x0;
	dz = k + 0.5f + bz * 0.5f - z0;
	if (dx == 0.0f) { c->x = i + 0.5f; t = c->z - (f32)k; }
	else if (dz == 0.0f) { c->z = k + 0.5f; t = c->x - (f32)i; }
	else t = ((c->x - x0) * dx + (c->z - z0) * dz) * 2.0f;
	c->x = x0 + dx * t;
	c->z = z0 + dz * t;
	c->y = y + CART_Y_OFFSET;
	mx = c->vx;
	mz = c->vz;
	if (ridden == index || c->mob) { mx *= 0.75f; mz *= 0.75f; }
	if (mx < -CART_MAX_SPEED) mx = -CART_MAX_SPEED;
	if (mx > CART_MAX_SPEED) mx = CART_MAX_SPEED;
	if (mz < -CART_MAX_SPEED) mz = -CART_MAX_SPEED;
	if (mz > CART_MAX_SPEED) mz = CART_MAX_SPEED;
	if (move_axis(c, &c->x, mx)) {
		c->bumped = 1;
		c->vx = 0.0f;
	}
	if (move_axis(c, &c->z, mz)) {
		c->bumped = 1;
		c->vz = 0.0f;
	}
	if (ay && floor_to_int(c->x) - i == ax && floor_to_int(c->z) - k == az) c->y += (f32)ay;
	else if (by && floor_to_int(c->x) - i == bx && floor_to_int(c->z) - k == bz) c->y += (f32)by;
	drag(c, index);
	if (had && rail_point(c->x, c->y, c->z, after)) {
		f32 gain = (before[1] - after[1]) * 0.05f;
		speed = sqrtf(c->vx * c->vx + c->vz * c->vz);
		if (speed > 0.0f) {
			c->vx = c->vx / speed * (speed + gain);
			c->vz = c->vz / speed * (speed + gain);
		}
		c->y = after[1];
	}
	{
		int ni = floor_to_int(c->x), nk = floor_to_int(c->z);
		if (ni != i || nk != k) {
			speed = sqrtf(c->vx * c->vx + c->vz * c->vz);
			c->vx = speed * (f32)(ni - i);
			c->vz = speed * (f32)(nk - k);
		}
	}
	if (c->kind == CART_FURNACE) {
		f32 d = c->push_x * c->push_x + c->push_z * c->push_z;
		if (d > 1.0e-4f && c->vx * c->vx + c->vz * c->vz > 0.001f) {
			d = sqrtf(d);
			c->push_x /= d;
			c->push_z /= d;
			if (c->push_x * c->vx + c->push_z * c->vz < 0.0f) c->push_x = c->push_z = 0.0f;
			else { c->push_x = c->vx; c->push_z = c->vz; }
		}
	}
	if (boost) {
		speed = sqrtf(c->vx * c->vx + c->vz * c->vz);
		if (speed > 0.01f) {
			c->vx += c->vx / speed * 0.06f;
			c->vz += c->vz / speed * 0.06f;
		} else if (shape == 1) {
			/* a resting cart is pushed off the block it leans on */
			if (is_opaque(block_at(i - 1, j, k))) c->vx = 0.02f;
			else if (is_opaque(block_at(i + 1, j, k))) c->vx = -0.02f;
		} else if (shape == 0) {
			if (is_opaque(block_at(i, j, k - 1))) c->vz = 0.02f;
			else if (is_opaque(block_at(i, j, k + 1))) c->vz = -0.02f;
		}
	}
}

/* EntityMinecart.func_94088_b: off the rails */
static void off_rail(Cart *c, int index)
{
	f32 fell = c->y;
	if (c->vx < -CART_MAX_SPEED) c->vx = -CART_MAX_SPEED;
	if (c->vx > CART_MAX_SPEED) c->vx = CART_MAX_SPEED;
	if (c->vz < -CART_MAX_SPEED) c->vz = -CART_MAX_SPEED;
	if (c->vz > CART_MAX_SPEED) c->vz = CART_MAX_SPEED;
	if (c->on_ground) { c->vx *= 0.5f; c->vy *= 0.5f; c->vz *= 0.5f; }
	c->on_ground = 0;
	if (move_axis(c, &c->y, c->vy)) {
		c->on_ground = c->vy < 0.0f;
		c->vy = 0.0f;
	}
	fell -= c->y;
	if (move_axis(c, &c->x, c->vx)) { c->vx = 0.0f; c->bumped = 1; }
	if (move_axis(c, &c->z, c->vz)) { c->vz = 0.0f; c->bumped = 1; }
	if (fell > 0.0f) c->fall += fell;
	if (c->on_ground) {
		if (c->kind == CART_TNT && c->fall >= 3.0f) { blow_up(index, c->fall / 10.0f); return; }
		c->fall = 0.0f;
	} else {
		c->vx *= 0.95f; c->vy *= 0.95f; c->vz *= 0.95f;
	}
}

/* EntityMinecartHopper: one item every four ticks, from the container above or lying on it. */
static void hopper_take(Cart *c)
{
	int x = floor_to_int(c->x), y = floor_to_int(c->y) + 1, z = floor_to_int(c->z), i, j;
	TileEntity *above = tile_find(x, y, z);
	ItemStack one;
	memset(&one, 0, sizeof one);
	if (above) {
		int n = tile_slot_count(above->type), first = above->type == TILE_FURNACE ? 2 : 0;
		for (i = first; i < n; ++i) {
			if (!above->slots[i].count) continue;
			one = above->slots[i];
			for (j = 0; j < 5; ++j) {
				ItemStack *s = &c->tile.slots[j];
				if (s->count && (s->item != one.item || s->wear != one.wear || s->count >= item_stack_max(s->item))) continue;
				if (s->count) ++s->count;
				else { *s = one; s->count = 1; }
				if (--above->slots[i].count == 0) memset(&above->slots[i], 0, sizeof above->slots[i]);
				redstone_notify(x, y, z);
				return;
			}
		}
		return;
	}
	for (i = 0; i < ENTITY_MAX; ++i) {
		Entity *e = &entities[i];
		if (!e->active || e->kind != ENTITY_ITEM || fabsf(e->x - c->x) > 0.75f || fabsf(e->z - c->z) > 0.75f || e->y < c->y - 0.5f || e->y > c->y + 1.5f) continue;
		for (j = 0; j < 5; ++j) {
			ItemStack *s = &c->tile.slots[j];
			while (e->count && (!s->count || (s->item == e->item && s->wear == e->wear && s->count < item_stack_max(s->item)))) {
				if (!s->count) { s->item = e->item; s->wear = e->wear; memcpy(s->ench, e->ench, sizeof s->ench); s->repair = e->repair; s->name = e->name; }
				++s->count;
				--e->count;
			}
		}
		if (!e->count) e->active = 0;
		return;
	}
}

/* Carts that overlap push each other apart, and the player pushes them by walking into them. */
static void jostle(int index)
{
	Cart *a = &carts[index];
	int i;
	for (i = 0; i <= CART_MAX; ++i) {
		f32 ox, oz, dx, dz, d, scale;
		Cart *b = i < CART_MAX ? &carts[i] : NULL;
		if (b) {
			/* EntityMinecart.applyEntityCollision between two carts, done once a tick from each side */
			f32 mean_x, mean_z;
			if (i == index || !b->active || fabsf(b->y - a->y) > CART_HEIGHT || fabsf(b->x - a->x) >= 1.18f || fabsf(b->z - a->z) >= 1.18f) continue;
			dx = a->x - b->x;
			dz = a->z - b->z;
			d = dx * dx + dz * dz;
			if (d < 1.0e-4f) continue;
			d = sqrtf(d);
			/* only those in line with each other */
			if (fabsf((dx * sinf(b->yaw) + dz * cosf(b->yaw)) / d) < 0.8f) continue;
			scale = 0.05f / d * (d > 1.0f ? 1.0f / d : 1.0f);
			dx *= scale;
			dz *= scale;
			mean_x = a->vx + b->vx;
			mean_z = a->vz + b->vz;
			if (a->kind == CART_FURNACE && b->kind != CART_FURNACE) {
				b->vx = b->vx * 0.2f + a->vx - dx; b->vz = b->vz * 0.2f + a->vz - dz;
				a->vx *= 0.95f; a->vz *= 0.95f;
			} else if (b->kind == CART_FURNACE && a->kind != CART_FURNACE) {
				a->vx = a->vx * 0.2f + b->vx + dx; a->vz = a->vz * 0.2f + b->vz + dz;
				b->vx *= 0.95f; b->vz *= 0.95f;
			} else {
				b->vx = b->vx * 0.2f + mean_x * 0.5f - dx; b->vz = b->vz * 0.2f + mean_z * 0.5f - dz;
				a->vx = a->vx * 0.2f + mean_x * 0.5f + dx; a->vz = a->vz * 0.2f + mean_z * 0.5f + dz;
			}
			continue;
		}
		if ((ridden >= 0 || spectator_mode || fabsf(player_y - PLAYER_EYE_HEIGHT - a->y) > 1.0f)) continue;
		ox = player_x;
		oz = player_z;
		dx = ox - a->x;
		dz = oz - a->z;
		d = dx * dx + dz * dz;
		if (d < 1.0e-4f || d > 0.98f * 0.98f) continue;
		d = sqrtf(d);
		scale = d < 1.0f ? 1.0f : 1.0f / d;
		dx = dx / d * scale * 0.05f;
		dz = dz / d * scale * 0.05f;
		a->vx -= dx; a->vz -= dz;
	}
}

int carts_seat(int index, int mob, f32 at[3])
{
	const Cart *c = &carts[index];
	f32 heading;
	if (!c->active || c->mob != mob + 1) return 0;
	drawn_position(c, &at[0], &at[1], &at[2], &heading);
	at[1] -= 0.3f;
	return 1;
}

/* The mobs beside a cart push it, and an empty one on the move takes up the first it runs into. */
static void pick_up(int index)
{
	Cart *c = &carts[index];
	f32 speed = c->vx * c->vx + c->vz * c->vz;
	int i;
	if (c->mob && (!mobs[c->mob - 1].active || mobs[c->mob - 1].dying || mobs[c->mob - 1].seat != index + 1)) c->mob = 0;
	for (i = 0; i < MOB_MAX; ++i) {
		Mob *m = &mobs[i];
		f32 dx, dz, d, reach;
		if (!m->active || m->dying || m->seat || c->mob == i + 1) continue;
		reach = CART_HALF + mobs_half_width(i) + 0.2f;
		dx = m->x - c->x;
		dz = m->z - c->z;
		if (fabsf(dx) >= reach || fabsf(dz) >= reach || m->y >= c->y - CART_Y_OFFSET + CART_HEIGHT || m->y + mobs_height(i) <= c->y - CART_Y_OFFSET) continue;
		if (c->kind == CART_RIDE && !c->mob && ridden != index && speed > 0.01f && !m->glue && !m->leash && m->kind != MOB_IRON_GOLEM && m->kind != MOB_SQUID && m->kind != MOB_BAT && m->kind != MOB_GHAST && m->kind < MOB_WITHER && !mobs_ridden(i)) {
			c->mob = i + 1;
			m->seat = (u8)(index + 1);
			continue;
		}
		d = dx * dx + dz * dz;
		if (d < 1.0e-4f) continue;
		d = sqrtf(d);
		d = 0.05f / d * (d > 1.0f ? 1.0f / d : 1.0f);
		c->vx -= dx * d;
		c->vz -= dz * d;
	}
}

int carts_segment_hit(const f32 a[3], const f32 b[3], f32 margin, f32 *t)
{
	int i, best = -1;
	for (i = 0; i < CART_MAX; ++i) {
		const Cart *c = &carts[i];
		f32 bottom = c->y - CART_Y_OFFSET, at;
		f32 low[3] = { c->x - CART_HALF - margin, bottom - margin, c->z - CART_HALF - margin };
		f32 high[3] = { c->x + CART_HALF + margin, bottom + CART_HEIGHT + margin, c->z + CART_HALF + margin };
		if (!c->active || i == ridden) continue;
		at = segment_box_hit(a, b, low, high);
		if (at >= 0.0f && at < *t) { *t = at; best = i; }
	}
	return best;
}

void carts_hurt(int index, f32 amount, int blast)
{
	Cart *c = &carts[index];
	if (index < 0 || index >= CART_MAX || !c->active) return;
	c->rock_dir = -c->rock_dir;
	c->hit_time = 10.0f;
	c->damage += amount * 10.0f;
	if (c->damage <= 40.0f) return;
	if (blast && c->kind == CART_TNT) c->fuse = 1; /* next tick, not from inside the blast that reached it */
	else break_cart(index);
}

int carts_place_of(int index, f32 at[3])
{
	if (!carts[index].active) return 0;
	at[0] = carts[index].x; at[1] = carts[index].y; at[2] = carts[index].z;
	return 1;
}

void carts_push(int index, f32 vx, f32 vy, f32 vz)
{
	carts[index].vx += vx; carts[index].vy += vy; carts[index].vz += vz;
}

static void cart_tick(int index, f32 forward)
{
	Cart *c = &carts[index];
	int i, j, k;
	f32 dx, dz;
	c->old_x = c->x; c->old_y = c->y; c->old_z = c->z; c->old_yaw = c->yaw;
	if (c->hit_time > 0.0f) c->hit_time -= 1.0f;
	if (c->damage > 0.0f) c->damage -= 1.0f;
	if (c->fuse > 0) {
		spawn_smoke(c->x, c->y + 0.5f, c->z, 0.0f, 0.0f, 0.0f, 1.0f);
		if (--c->fuse == 0) { blow_up(index, sqrtf(c->vx * c->vx + c->vz * c->vz)); return; }
	}
	jostle(index);
	pick_up(index);
	c->bumped = 0;
	c->vy -= 0.04f;
	i = floor_to_int(c->x); j = floor_to_int(c->y); k = floor_to_int(c->z);
	if (is_rail(block_at(i, j - 1, k))) --j;
	if (is_rail(block_at(i, j, k))) {
		int block = block_at(i, j, k);
		c->on_ground = 0;
		move_along(c, index, i, j, k, forward);
		if (!c->active) return;
		if (block == BLOCK_DETECTOR_RAIL) redstone_detector(i, j, k);
		if (block == BLOCK_ACTIVATOR_RAIL && (bdata_get(i, j, k) & RAIL_POWERED) && c->kind == CART_TNT && c->fuse < 0) {
			c->fuse = 80;
			sound_play_fuse_at(c->x, c->y, c->z);
		}
	} else off_rail(c, index);
	if (!c->active) return;
	if (c->kind == CART_TNT && c->bumped) {
		/* EntityMinecartTNT.onUpdate: against a wall with speed left, as past a bend */
		f32 speed = c->vx * c->vx + c->vz * c->vz;
		if (speed >= 0.01f) { blow_up(index, sqrtf(speed)); return; }
	}
	if (c->kind == CART_FURNACE) {
		if (c->fuel > 0) --c->fuel;
		if (c->fuel <= 0) c->push_x = c->push_z = 0.0f;
		else if (rand() % 4 == 0) spawn_smoke(c->x, c->y + 0.8f, c->z, 0.0f, 0.0f, 0.0f, 2.5f);
	}
	if (c->kind == CART_HOPPER && (cart_ticks & 3) == 0) {
		/* an activator rail that has power locks it */
		if (!(block_at(i, j, k) == BLOCK_ACTIVATOR_RAIL && (bdata_get(i, j, k) & RAIL_POWERED))) hopper_take(c);
	}
	dx = c->x - c->old_x;
	dz = c->z - c->old_z;
	if (dx * dx + dz * dz > 0.001f) {
		/* the body is the same both ways round: it turns the short way to lie along the rail */
		f32 turn = fmodf(atan2f(dx, dz) - c->yaw, PI);
		if (turn > PI * 0.5f) turn -= PI;
		if (turn < -PI * 0.5f) turn += PI;
		c->yaw += turn;
	}
	{
		f32 run = sqrtf(dx * dx + dz * dz), rise = c->y - c->old_y;
		f32 facing = sinf(c->yaw) * dx + cosf(c->yaw) * dz;
		if (run > 0.01f) c->tilt = atan2f(rise, run) * (facing < 0.0f ? -1.0f : 1.0f);
		else if (c->on_ground) c->tilt = 0.0f;
	}
	if (c->y < -8.0f) {
		c->active = 0;
		if (ridden == index) ridden = -1;
	}
}

static void drawn_position(const Cart *c, f32 *x, f32 *y, f32 *z, f32 *heading)
{
	f32 turn = c->yaw - c->old_yaw;
	*x = c->old_x + (c->x - c->old_x) * tick_part;
	*y = c->old_y + (c->y - c->old_y) * tick_part;
	*z = c->old_z + (c->z - c->old_z) * tick_part;
	*heading = c->old_yaw + turn * tick_part;
}

void carts_update(f32 forward, f32 ticks)
{
	int i, steps;
	tick_part += ticks;
	for (steps = 0; tick_part >= 1.0f && steps < 4; ++steps, tick_part -= 1.0f) {
		++cart_ticks;
		for (i = 0; i < CART_MAX; ++i) {
			Cart *c = &carts[i];
			/* a cart waits until the blocks around it are there */
			if (!c->active || !ground_ready(c->x, c->z, 0.9f)) continue;
			cart_tick(i, forward);
		}
	}
	if (tick_part >= 1.0f) tick_part = 0.0f;
	{
		/* MovingSoundMinecart: a rumble that grows with the speed, louder from inside */
		f32 best = 0.0f, bx = 0.0f, by = 0.0f, bz = 0.0f;
		for (i = 0; i < CART_MAX; ++i) {
			const Cart *c = &carts[i];
			f32 speed, dx, dy, dz, loud;
			if (!c->active) continue;
			speed = sqrtf(c->vx * c->vx + c->vz * c->vz);
			if (speed < 0.01f) continue;
			if (i == ridden) loud = fminf(speed, 1.0f) * 0.75f + 0.05f;
			else {
				dx = c->x - player_x; dy = c->y - player_y; dz = c->z - player_z;
				loud = fminf(speed, 0.5f) * 0.7f * (1.0f - sqrtf(dx * dx + dy * dy + dz * dz) / 16.0f);
			}
			if (loud > best) { best = loud; bx = c->x; by = c->y; bz = c->z; }
		}
		sound_minecart(best, bx, by, bz);
		best = 0.0f;
		if (ridden >= 0 && carts[ridden].active) {
			const f32 speed = sqrtf(carts[ridden].vx * carts[ridden].vx + carts[ridden].vz * carts[ridden].vz);
			if (speed >= 0.01f) best = fminf(speed, 1.0f) * 0.75f;
		}
		sound_minecart_inside(best);
	}
	if (ridden >= 0) {
		f32 x, y, z, heading;
		drawn_position(&carts[ridden], &x, &y, &z, &heading);
		player_x = x;
		player_y = y + CART_SEAT_EYE;
		player_z = z;
	}
}

void carts_dismount(void)
{
	const Cart *c;
	if (ridden < 0) return;
	c = &carts[ridden];
	ridden = -1;
	player_dismount_beside(c->x, c->y, c->z, c->y - CART_Y_OFFSET + CART_HEIGHT);
}

/* ItemMinecart.onItemUse: only onto a rail. */
int carts_place(int item)
{
	int kind, shape;
	for (kind = 0; kind < 5; ++kind)
		if (cart_items[kind] == item) break;
	if (kind == 5) return 0;
	if (!target_valid || !is_rail(block_at(target_x, target_y, target_z))) return 1;
	shape = rail_shape(target_x, target_y, target_z);
	if (carts_on(target_x, target_y, target_z)) return 1;
	{
		Cart *c = add_cart(kind, target_x + 0.5f, target_y + 0.5f + (shape >= 2 && shape <= 5 ? 0.5f : 0.0f), target_z + 0.5f);
		if (!c) return 1;
		c->yaw = c->old_yaw = shape == 1 || shape == 2 || shape == 3 ? PI * 0.5f : 0.0f;
		if (survival_active) consume_hand_item();
	}
	return 1;
}

/* The cart crossed by the view ray within reach and before the targeted block, or -1. The ridden one is left out. */
static int under_crosshair(void)
{
	f32 origin[3] = { player_x, player_y, player_z };
	f32 dir[3] = { sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch) };
	f32 limit = CART_REACH;
	int i, k, best = -1;
	if (spectator_mode) return -1;
	if (target_valid && !is_rail(block_at(target_x, target_y, target_z))) {
		f32 bx = target_x + 0.5f - origin[0], by = target_y + 0.5f - origin[1], bz = target_z + 0.5f - origin[2];
		f32 block_dist = sqrtf(bx * bx + by * by + bz * bz);
		if (block_dist < limit) limit = block_dist;
	}
	for (i = 0; i < CART_MAX; ++i) {
		const Cart *c = &carts[i];
		f32 low[3], high[3], near = 0.0f, far = limit;
		if (!c->active || i == ridden) continue;
		low[0] = c->x - CART_HALF; high[0] = c->x + CART_HALF;
		low[1] = c->y - CART_Y_OFFSET; high[1] = low[1] + CART_HEIGHT;
		low[2] = c->z - CART_HALF; high[2] = c->z + CART_HALF;
		for (k = 0; k < 3; ++k) {
			f32 a = (low[k] - origin[k]) / (fabsf(dir[k]) < 1.0e-6f ? 1.0e-6f : dir[k]);
			f32 b = (high[k] - origin[k]) / (fabsf(dir[k]) < 1.0e-6f ? 1.0e-6f : dir[k]);
			if (a > b) { f32 swap = a; a = b; b = swap; }
			if (a > near) near = a;
			if (b < far) far = b;
		}
		if (near <= far) {
			best = i;
			limit = near;
		}
	}
	return best;
}

int carts_in_view(void) { return under_crosshair() >= 0; }

void carts_attack_view(void)
{
	int index = under_crosshair();
	if (index < 0) return;
	carts_hurt(index, survival_active ? effect_attack(1.0f + (f32)item_def(hand_item())->attack) : 100.0f, 0);
}

int carts_use_view(void)
{
	int index = under_crosshair();
	Cart *c;
	if (index < 0) return 0;
	c = &carts[index];
	if (c->kind == CART_CHEST) container_open(UI_CHEST, &c->tile);
	else if (c->kind == CART_HOPPER) container_open(UI_HOPPER, &c->tile);
	else if (c->kind == CART_FURNACE) {
		/* EntityMinecartFurnace.interactFirst: a piece of coal is 3600 ticks, and it sets off away from the player */
		if (hand_item() == ITEM_COAL || hand_item() == ITEM_CHARCOAL) {
			if (survival_active) consume_hand_item();
			c->fuel += 3600;
		}
		c->push_x = c->x - player_x;
		c->push_z = c->z - player_z;
	} else if (c->kind == CART_RIDE && ridden < 0 && !mobs_riding() && !boats_riding()) {
		ridden = index;
		c->mob = 0; /* a mob in it gets out */
		player_flying = 0;
	}
	return 1;
}

int carts_pack(CartRecord *out)
{
	int i, count = 0;
	for (i = 0; i < CART_MAX; ++i) {
		const Cart *c = &carts[i];
		CartRecord *r = &out[count];
		if (!c->active) continue;
		memset(r, 0, sizeof *r);
		r->x = c->x; r->y = c->y; r->z = c->z; r->vx = c->vx; r->vz = c->vz; r->push_x = c->push_x; r->push_z = c->push_z; r->yaw = c->yaw;
		r->fuel = c->fuel; r->fuse = (s16)c->fuse; r->kind = c->kind;
		memcpy(r->slots, c->tile.slots, sizeof r->slots);
		++count;
	}
	return count;
}

void carts_unpack(const CartRecord *in, int count)
{
	int i;
	carts_reset();
	for (i = 0; i < count && i < CART_MAX; ++i) {
		const CartRecord *r = &in[i];
		Cart *c;
		if (r->kind > CART_HOPPER || !(c = add_cart(r->kind, r->x, r->y, r->z))) continue;
		c->vx = r->vx; c->vz = r->vz; c->push_x = r->push_x; c->push_z = r->push_z;
		c->yaw = c->old_yaw = r->yaw; c->fuel = r->fuel; c->fuse = r->fuse;
		memcpy(c->tile.slots, r->slots, sizeof c->tile.slots);
	}
}

/* ModelMinecart: the floor, four sides and the inner floor, pixels, y down. */
typedef struct {
	f32 pivot[3], min[3];
	int size[3], u, v;
	f32 rx, ry;
} CartPart;

static const CartPart parts[6] = {
	{ { 0, 4, 0 }, { -10, -8, -1 }, { 20, 16, 2 }, 0, 10, PI * 0.5f, 0.0f },
	{ { -9, 4, 0 }, { -8, -9, -1 }, { 16, 8, 2 }, 0, 0, 0.0f, PI * 1.5f },
	{ { 9, 4, 0 }, { -8, -9, -1 }, { 16, 8, 2 }, 0, 0, 0.0f, PI * 0.5f },
	{ { 0, 4, -7 }, { -8, -9, -1 }, { 16, 8, 2 }, 0, 0, 0.0f, PI },
	{ { 0, 4, 7 }, { -8, -9, -1 }, { 16, 8, 2 }, 0, 0, 0.0f, 0.0f },
	{ { 0, 4.1f, 0 }, { -9, -7, -1 }, { 18, 14, 1 }, 44, 10, -PI * 0.5f, 0.0f }
};

static void draw_cart(const Cart *c)
{
	f32 x, y, z, heading, hs, hc, ts, tc, roll, damage = c->damage - tick_part, hit = c->hit_time - tick_part;
	GXColor light;
	int p, n_c, k, face, i;
	drawn_position(c, &x, &y, &z, &heading);
	hs = sinf(heading);
	hc = cosf(heading);
	ts = sinf(c->tilt);
	tc = cosf(c->tilt);
	roll = hit > 0.0f ? sinf(hit) * hit * (damage > 0.0f ? damage : 0.0f) / 10.0f * c->rock_dir * PI / 180.0f : 0.0f;
	light = light_color_at(floor_to_int(x), floor_to_int(y + 0.3f), floor_to_int(z));
	GX_Begin(GX_QUADS, GX_VTXFMT6, 6 * 24);
	for (p = 0; p < 6; ++p) {
		const CartPart *part = &parts[p];
		f32 world[8][3], centre[3] = { 0.0f, 0.0f, 0.0f };
		f32 sx = sinf(part->rx), cx = cosf(part->rx), sy = sinf(part->ry), cy = cosf(part->ry);
		for (n_c = 0; n_c < 8; ++n_c) {
			f32 lx = part->min[0] + ((n_c & 1) ? part->size[0] : 0);
			f32 ly = part->min[1] + ((n_c & 2) ? part->size[1] : 0);
			f32 lz = part->min[2] + ((n_c & 4) ? part->size[2] : 0);
			f32 y1 = ly * cx - lz * sx, z1 = ly * sx + lz * cx;
			f32 along = -(lx * cy + z1 * sy + part->pivot[0]) / 16.0f;
			f32 up = -(y1 + part->pivot[1]) / 16.0f;
			f32 side = (-lx * sy + z1 * cy + part->pivot[2]) / 16.0f;
			f32 up2 = up * cosf(roll) - side * sinf(roll), along2;
			side = up * sinf(roll) + side * cosf(roll);
			/* nose up or down with the slope */
			along2 = along * tc - up2 * ts;
			up2 = along * ts + up2 * tc;
			world[n_c][0] = x + hs * along2 - hc * side;
			world[n_c][1] = y + up2;
			world[n_c][2] = z + hc * along2 + hs * side;
			for (k = 0; k < 3; ++k) centre[k] += world[n_c][k] * 0.125f;
		}
		for (face = 0; face < 6; ++face) {
			f32 uv[4][2], n[3] = { 0.0f, 0.0f, 0.0f }, length, shade;
			GXColor colour;
			for (i = 0; i < 4; ++i)
				for (k = 0; k < 3; ++k) n[k] += world[model_box_corners[face][i]][k] * 0.25f - centre[k] * 0.25f;
			length = fabsf(n[0]) + fabsf(n[1]) + fabsf(n[2]);
			shade = length > 0.0f ? (0.6f * fabsf(n[0]) + 0.8f * fabsf(n[2]) + (n[1] > 0.0f ? 1.0f : 0.5f) * fabsf(n[1])) / length : 1.0f;
			colour = shade_colour(light, shade, 0xFFFFFF);
			model_box_uv(part->u, part->v, part->size[0], part->size[1], part->size[2], face, 64.0f, 32.0f, uv);
			for (i = 0; i < 4; ++i) {
				int corner = model_box_corners[face][i];
				world_vertex(world[corner][0], world[corner][1], world[corner][2]);
				GX_Color4u8(colour.r, colour.g, colour.b, colour.a);
				GX_TexCoord2f32(uv[i][0], uv[i][1]);
			}
		}
	}
	GX_End();
}

void carts_draw(void)
{
	static const u16 cargo[5] = { BLOCK_AIR, BLOCK_CHEST, BLOCK_FURNACE_LIT, BLOCK_TNT, BLOCK_HOPPER };
	static const f32 above[5] = { 0.0f, 0.375f, 0.28125f, 0.28125f, 0.046875f }; /* getDefaultDisplayTileOffset, in sixteenths of three quarters */
	int i, drawn = 0, loaded = 0;
	for (i = 0; i < CART_MAX; ++i) {
		const Cart *c = &carts[i];
		f32 dx, dz;
		if (!c->active) continue;
		dx = c->x - player_x;
		dz = c->z - player_z;
		if (dx * dx + dz * dz > MOB_DRAW_RANGE * MOB_DRAW_RANGE) continue;
		if (!loaded) {
			setup_mob_pipeline();
			GX_SetCullMode(GX_CULL_FRONT); /* closed boxes: only the near faces, or the backs flicker through where two lie together */
			GX_LoadTexObj(&cart_tex, GX_TEXMAP0);
			loaded = 1;
		}
		draw_cart(c);
		drawn = 1;
	}
	if (!drawn) return;
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_TRUE);
	for (i = 0; i < CART_MAX; ++i) {
		const Cart *c = &carts[i];
		f32 x, y, z, heading, swell = 1.0f;
		if (!c->active || c->kind == CART_RIDE) continue;
		drawn_position(c, &x, &y, &z, &heading);
		if ((x - player_x) * (x - player_x) + (z - player_z) * (z - player_z) > MOB_DRAW_RANGE * MOB_DRAW_RANGE) continue;
		/* a lit TNT cart flashes, and swells before it goes */
		if (c->fuse >= 0 && c->fuse < 10) {
			swell = 1.0f - (f32)c->fuse / 10.0f;
			swell = 1.0f + swell * swell * swell * swell * 0.3f;
		}
		draw_cargo_block(cargo[c->kind], x, y + above[c->kind], z, 0.75f * swell, heading, c->fuse > 0 && (c->fuse / 5) % 2 == 0);
	}
	GX_SetCullMode(GX_CULL_NONE);
}
