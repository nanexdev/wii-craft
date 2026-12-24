#include <math.h>
#include <string.h>
#include "projectiles.h"
#include "arrows.h"
#include "enchant.h"
#include "blocks.h"
#include "blast.h"
#include "gameplay.h"
#include "menu.h"
#include "particles.h"
#include "world_edit.h"
#include "items.h"
#include "lighting.h"
#include "mesh.h"
#include "mobs.h"
#include "sd_assets.h"
#include "sound.h"
#include "state.h"
#include "world.h"

#define ARROW_PI 3.1415927f
#define ARROW_DEG 57.295776f /* degrees per radian */
#define ARROW_SCALE 0.05625f /* model pixel to blocks, bnb */
#define ARROW_BOW_FULL_TICKS 20.0f /* a full draw takes 20 ticks */
#define ARROW_BOW_MIN 0.1f /* weaker draws do not fire */
#define ARROW_BOW_SPEED 3.0f /* blocks per tick at full draw: 2.0 from ItemBow times 1.5 from the EntityArrow constructor */
#define ARROW_BOW_INACCURACY 1.0f
#define ARROW_BOW_DAMAGE 2.0f
#define ARROW_SKELETON_SPEED 1.6f
#define ARROW_IGNORE_SHOOTER_TICKS 5.0f
#define ARROW_STEP 0.1f /* blocks between block collision samples */
#define ARROW_SHOOTER_PLAYER (-1)

Arrow arrows[ARROW_MAX];

static TPLFile arrow_tpl;
static GXTexObj arrow_tex;
static u32 arrow_seed = 1;
static f32 bow_ticks;
static int bow_drawing;

static f32 arrow_rand(void)
{
	arrow_seed ^= arrow_seed << 13;
	arrow_seed ^= arrow_seed >> 17;
	arrow_seed ^= arrow_seed << 5;
	return (f32)(arrow_seed & 0xFFFFFFu) / 16777216.0f;
}

/* Gaussian sample, mean 0, deviation 1, like java.util.Random.nextGaussian. */
static f32 arrow_gauss(void)
{
	f32 u = arrow_rand(), v = arrow_rand();
	if (u < 1.0e-6f) u = 1.0e-6f;
	return sqrtf(-2.0f * logf(u)) * cosf(2.0f * ARROW_PI * v);
}

int arrows_load_textures(void)
{
	if (!sd_asset_open_tpl(&arrow_tpl, "arrow.tpl", NULL)) return 0;
	if (TPL_GetTexture(&arrow_tpl, 0, &arrow_tex) < 0) return 0;
	GX_InitTexObjFilterMode(&arrow_tex, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&arrow_tex, GX_CLAMP, GX_CLAMP);
	return 1;
}

void arrows_reset(void)
{
	memset(arrows, 0, sizeof(arrows));
	arrow_seed = (world_seed ^ 0x2545f491u) | 1u;
	bow_ticks = 0.0f;
	bow_drawing = 0;
}

/* Sets the rotation from the motion, as EntityArrow.onUpdate does. */
static void arrow_face_motion(Arrow *a)
{
	f32 horizontal = sqrtf(a->vx * a->vx + a->vz * a->vz);
	a->yaw = atan2f(a->vx, a->vz) * ARROW_DEG;
	a->pitch = atan2f(a->vy, horizontal) * ARROW_DEG;
}

/* EntityArrow.setThrowableHeading: normalise, add 0.0075 * inaccuracy of gaussian noise per axis, scale to speed. */
static void arrow_set_heading(Arrow *a, f32 dx, f32 dy, f32 dz, f32 speed, f32 inaccuracy)
{
	f32 len = sqrtf(dx * dx + dy * dy + dz * dz);
	if (len < 1.0e-6f) len = 1.0f;
	dx = dx / len + arrow_gauss() * 0.0075f * inaccuracy;
	dy = dy / len + arrow_gauss() * 0.0075f * inaccuracy;
	dz = dz / len + arrow_gauss() * 0.0075f * inaccuracy;
	a->vx = dx * speed;
	a->vy = dy * speed;
	a->vz = dz * speed;
	arrow_face_motion(a);
}

static Arrow *arrow_alloc(void)
{
	int i, oldest = 0;
	f32 oldest_age = -1.0f;
	for (i = 0; i < ARROW_MAX; ++i) {
		if (!arrows[i].active) {
			memset(&arrows[i], 0, sizeof(Arrow));
			arrows[i].active = 1;
			return &arrows[i];
		}
		/* Pool is full: reuse the arrow that has been stuck the longest. */
		if (arrows[i].in_ground && arrows[i].stuck > oldest_age) {
			oldest_age = arrows[i].stuck;
			oldest = i;
		}
	}
	memset(&arrows[oldest], 0, sizeof(Arrow));
	arrows[oldest].active = 1;
	return &arrows[oldest];
}

/* Mob shot: EntityArrow(world, shooter, target, speed, inaccuracy). The arrow starts a block in front of the shooter at eye height minus 0.1, and aims at a third of the target's height with a lob that grows with distance. */
Arrow *arrow_shoot_mob(int mob_index, f32 sx, f32 sy, f32 sz, f32 eye_height, f32 tx, f32 ty, f32 tz, f32 target_height, f32 power)
{
	Arrow *a = arrow_alloc();
	f32 dx = tx - sx, dz = tz - sz, d3 = sqrtf(dx * dx + dz * dz), dy;
	f32 inaccuracy = (f32)(14 - world_settings.difficulty * 4);
	a->shooter = (s8)mob_index;
	a->punch = a->flame = 0;
	a->pickup = ARROW_NO_PICKUP;
	a->x = sx;
	a->y = sy + eye_height - 0.1f;
	a->z = sz;
	if (d3 >= 1.0e-7f) {
		a->x += dx / d3;
		a->z += dz / d3;
	}
	dy = ty + target_height / 3.0f - a->y;
	a->damage = power * 2.0f + arrow_gauss() * 0.25f + (f32)world_settings.difficulty * 0.11f;
	arrow_set_heading(a, dx, dy + d3 * 0.2f, dz, ARROW_SKELETON_SPEED, inaccuracy);
	sound_play_bow_at(1.0f / (arrow_rand() * 0.4f + 0.8f), sx, sy, sz);
	return a;
}

void arrow_shoot_block(f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz)
{
	Arrow *a = arrow_alloc();
	a->shooter = -1;
	a->pickup = ARROW_PICKUP_ANY;
	a->x = x; a->y = y; a->z = z;
	a->damage = 2.0f;
	arrow_set_heading(a, dx, dy, dz, 1.1f, 6.0f);
	sound_play_bow(1.2f);
}

/* Player shot, from the eye. power is the bow charge 0.1 to 1, the arrow gets 2 * power times 1.5. */
static void arrow_shoot_player(f32 power, int creative_pickup)
{
	Arrow *a = arrow_alloc();
	f32 right_x = -cosf(yaw), right_z = sinf(yaw);
	f32 dx = sinf(yaw) * cosf(pitch), dy = sinf(pitch), dz = cosf(yaw) * cosf(pitch);
	a->shooter = ARROW_SHOOTER_PLAYER;
	a->pickup = creative_pickup ? ARROW_PICKUP_CREATIVE : ARROW_PICKUP_ANY;
	a->x = player_x + right_x * 0.16f;
	a->y = player_y - 0.1f;
	a->z = player_z + right_z * 0.16f;
	a->damage = ARROW_BOW_DAMAGE;
	if (held_ench(EN_POWER)) a->damage += (f32)held_ench(EN_POWER) * 0.5f + 0.5f;
	a->punch = (u8)held_ench(EN_PUNCH);
	a->flame = (u8)held_ench(EN_FLAME);
	a->critical = power >= 1.0f;
	arrow_set_heading(a, dx, dy, dz, power * ARROW_BOW_SPEED, ARROW_BOW_INACCURACY);
	sound_play_bow(1.0f / (arrow_rand() * 0.4f + 1.2f) + power * 0.5f);
}

void bow_cancel(void)
{
	bow_drawing = 0;
	bow_ticks = 0.0f;
}

f32 bow_charge(void)
{
	return bow_drawing ? bow_ticks : 0.0f;
}

static int bow_in_hand(void)
{
	const ItemStack *stack = &inventory[hotbar_selection];
	return stack->count && stack->item == ITEM_BOW;
}

/* ItemBow: draw while the place button is held, fire on release. The draw needs an arrow unless creative, and the arrow is used up when it flies. */
void bow_update(u32 pressed, u32 held, f32 ticks)
{
	int creative = !survival_active;
	(void)pressed;
	if (spectator_mode || inventory_open || !bow_in_hand()) {
		bow_drawing = 0;
		bow_ticks = 0.0f;
		return;
	}
	if (held & IN_PLACE) {
		if (!bow_drawing) {
			if (creative || inventory_count(ITEM_ARROW) > 0) {
				bow_drawing = 1;
				bow_ticks = 0.0f;
			}
		} else {
			bow_ticks += ticks;
		}
		return;
	}
	if (bow_drawing) {
		f32 f = bow_ticks / ARROW_BOW_FULL_TICKS;
		f = (f * f + f * 2.0f) / 3.0f;
		bow_drawing = 0;
		bow_ticks = 0.0f;
		if (f < ARROW_BOW_MIN) return;
		if (f > 1.0f) f = 1.0f;
		/* Infinity: the arrow is not used up, and the one that flies cannot be picked up */
		arrow_shoot_player(f, creative || held_ench(EN_INFINITY));
		if (!creative) {
			if (!held_ench(EN_INFINITY)) inventory_take(ITEM_ARROW);
			hand_item_damage(1);
		}
	}
}

/* True when the cell stops arrows. Fluids and plants let them through. */
static int arrow_blocked(int x, int y, int z)
{
	return is_collidable(block_at(x, y, z));
}

/* Walks from a to b and returns the fraction of the way to the first blocked cell, or -1 when the path is clear. The cell is stored in cell. */
static f32 arrow_block_hit(const f32 a[3], const f32 b[3], int cell[3])
{
	f32 d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
	f32 len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	int steps = (int)(len / ARROW_STEP) + 1, i, j;
	f32 lo = 0.0f, hi;
	for (i = 1; i <= steps; ++i) {
		f32 t = (f32)i / (f32)steps;
		int cx = floor_to_int(a[0] + d[0] * t), cy = floor_to_int(a[1] + d[1] * t), cz = floor_to_int(a[2] + d[2] * t);
		if (!arrow_blocked(cx, cy, cz)) {
			lo = t;
			continue;
		}
		hi = t;
		for (j = 0; j < 5; ++j) {
			f32 mid = (lo + hi) * 0.5f;
			if (arrow_blocked(floor_to_int(a[0] + d[0] * mid), floor_to_int(a[1] + d[1] * mid), floor_to_int(a[2] + d[2] * mid))) hi = mid;
			else lo = mid;
		}
		cell[0] = cx;
		cell[1] = cy;
		cell[2] = cz;
		return lo;
	}
	return -1.0f;
}

/* Damage of a hit: ceil(speed * damage), plus up to half of that again for a critical arrow. */
static int arrow_hit_damage(Arrow *a, f32 speed)
{
	int k = (int)ceilf(speed * a->damage);
	if (a->critical) k += (int)(arrow_rand() * (f32)(k / 2 + 2));
	return k;
}

static void arrow_stick(Arrow *a, const f32 start[3], const f32 end[3], f32 t, const int cell[3])
{
	f32 speed = sqrtf(a->vx * a->vx + a->vy * a->vy + a->vz * a->vz);
	a->gx = (s16)cell[0];
	a->gy = (s16)cell[1];
	a->gz = (s16)cell[2];
	a->block = block_at(cell[0], cell[1], cell[2]);
	a->x = start[0] + (end[0] - start[0]) * t;
	a->y = start[1] + (end[1] - start[1]) * t;
	a->z = start[2] + (end[2] - start[2]) * t;
	if (speed > 1.0e-6f) {
		a->x -= a->vx / speed * 0.05f;
		a->y -= a->vy / speed * 0.05f;
		a->z -= a->vz / speed * 0.05f;
	}
	a->vx = a->vy = a->vz = 0.0f;
	a->in_ground = 1;
	a->shake = ARROW_SHAKE_TICKS;
	a->critical = 0;
	a->stuck = 0.0f;
	sound_play_bowhit_at(a->x, a->y, a->z);
	if (a->flame && a->block == BLOCK_TNT) {
		/* BlockTNT.onEntityCollidedWithBlock: a burning arrow sets it off */
		set_block(cell[0], cell[1], cell[2], BLOCK_AIR);
		tnt_prime(cell[0] + 0.5f, (f32)cell[1], cell[2] + 0.5f, 80);
	}
}

/* Player box grown by the arrow margin, used for mob arrows. */
static f32 arrow_player_hit(const f32 a[3], const f32 b[3])
{
	f32 lo[3] = { player_x - PLAYER_RADIUS - ARROW_HIT_MARGIN, player_y - PLAYER_EYE_HEIGHT - ARROW_HIT_MARGIN, player_z - PLAYER_RADIUS - ARROW_HIT_MARGIN };
	f32 hi[3] = { player_x + PLAYER_RADIUS + ARROW_HIT_MARGIN, player_y - PLAYER_EYE_HEIGHT + PLAYER_HEIGHT + ARROW_HIT_MARGIN, player_z + PLAYER_RADIUS + ARROW_HIT_MARGIN };
	return segment_box_hit(a, b, lo, hi);
}

/* A stuck arrow can be picked up when the player stands near it. */
static void arrow_try_pickup(Arrow *a)
{
	f32 dx = a->x - player_x, dz = a->z - player_z;
	int ok;
	if (a->shake > 0.0f || spectator_mode) return;
	if (fabsf(dx) > PLAYER_RADIUS + 1.0f || fabsf(dz) > PLAYER_RADIUS + 1.0f) return;
	if (a->y < player_y - PLAYER_EYE_HEIGHT - 0.5f || a->y > player_y - PLAYER_EYE_HEIGHT + PLAYER_HEIGHT + 0.5f) return;
	if (a->pickup == ARROW_PICKUP_ANY) ok = inventory_give(ITEM_ARROW, 1) == 0;
	else ok = a->pickup == ARROW_PICKUP_CREATIVE && !survival_active;
	if (ok) a->active = 0;
}

static void arrow_fly(Arrow *a, f32 ticks)
{
	f32 start[3] = { a->x, a->y, a->z };
	f32 end[3] = { a->x + a->vx * ticks, a->y + a->vy * ticks, a->z + a->vz * ticks };
	f32 speed = sqrtf(a->vx * a->vx + a->vy * a->vy + a->vz * a->vz);
	f32 block_t, best_t, t;
	int cell[3], hit_mob = -1, hit_player = 0, thing;
	a->age += ticks;
	if (a->critical) {
		/* EntityArrow.onUpdate: four stars a tick along the way of a full draw */
		int i, n = (int)(4.0f * ticks + arrow_rand());
		for (i = 0; i < n; ++i) {
			f32 k = (f32)i / (f32)n * ticks;
			spawn_crit(a->x + a->vx * k, a->y + a->vy * k, a->z + a->vz * k, -a->vx, -a->vy + 0.2f, -a->vz, 0);
		}
	}
	block_t = arrow_block_hit(start, end, cell);
	best_t = block_t >= 0.0f ? block_t : 2.0f;
	if (a->shooter == ARROW_SHOOTER_PLAYER && projectile_deflect_path(start, end)) {
		a->active = 0;
		return;
	}
	/* Mobs, nearest first. The shooter is skipped for the first few ticks. */
	{
		int ignore = a->age >= ARROW_IGNORE_SHOOTER_TICKS ? -2 : a->shooter;
		int index = mobs_segment_hit(start, end, ARROW_HIT_MARGIN, ignore, &t);
		if (index >= 0 && t < best_t) {
			best_t = t;
			hit_mob = index;
		}
	}
	if (a->shooter != ARROW_SHOOTER_PLAYER && !spectator_mode) {
		t = arrow_player_hit(start, end);
		if (t >= 0.0f && t < best_t) {
			best_t = t;
			hit_mob = -1;
			hit_player = 1;
		}
	}
	t = best_t;
	if ((thing = thing_on_path(start, end, ARROW_HIT_MARGIN, &t)) != 0) {
		thing_struck(thing, (f32)arrow_hit_damage(a, speed), 0);
		sound_play_bowhit_at(a->x, a->y, a->z);
		a->active = 0;
		return;
	}
	if (hit_mob >= 0 && mobs[hit_mob].kind == MOB_ENDERMAN) {
		/* it is gone before the arrow arrives, which flies on */
		mobs_arrow_damage(hit_mob, 0.0f, a->vx, a->vz);
		hit_mob = -1;
	}
	/* EntityWither: armoured it turns every arrow, and it takes nothing from its own undead kind */
	if (hit_mob >= 0 && (mobs_deflects_arrows(hit_mob) || (mobs[hit_mob].kind == MOB_WITHER && a->shooter >= 0 && mobs[a->shooter].kind == MOB_SKELETON))) {
		/* EntityArrow: a blow that does nothing turns the arrow back */
		a->vx *= -0.1f;
		a->vy *= -0.1f;
		a->vz *= -0.1f;
		return;
	}
	if (hit_mob >= 0) {
		if (a->shooter == ARROW_SHOOTER_PLAYER) {
			damage_kind = DMG_PROJECTILE;
			mobs_hurt_from(hit_mob, (f32)arrow_hit_damage(a, speed), player_x, player_z, 1); /* the knock comes from the shooter, not the arrow */
			damage_kind = DMG_GENERIC;
			mobs_arrow_landed(hit_mob);
			if (a->punch) mobs_push(hit_mob, a->vx / speed * 0.6f * (f32)a->punch, 0.1f, a->vz / speed * 0.6f * (f32)a->punch);
			if (a->flame) mobs_ignite(hit_mob, 100.0f);
		}
		else {
			int alive = !mobs[hit_mob].dying;
			mobs_arrow_damage(hit_mob, (f32)arrow_hit_damage(a, speed), a->vx, a->vz);
			if (alive) mobs_shot_by_mob(hit_mob, a->shooter);
		}
		sound_play_bowhit_at(a->x, a->y, a->z);
		a->active = 0;
		return;
	}
	if (hit_player) {
		damage_kind = DMG_PROJECTILE;
		f32 hit = (f32)arrow_hit_damage(a, speed);
		if (a->shooter >= 0) hit = difficulty_scaled_damage(hit); /* EntityDamageSource.isDifficultyScaled: a living shooter's arrow, not a dispenser's */
		if (hurt_player(hit)) {
			/* the knock comes from the shooter, as for DamageSource.causeArrowDamage; a shooter that is gone leaves the arrow's own line */
			if (a->shooter >= 0 && a->shooter < MOB_MAX) player_knockback(mobs[a->shooter].x, mobs[a->shooter].z);
			else player_knockback(a->x - a->vx, a->z - a->vz);
			if (a->punch) player_push(a->vx / speed * 0.6f * (f32)a->punch, 0.1f, a->vz / speed * 0.6f * (f32)a->punch);
			if (a->flame) player_burn_ticks = fmaxf(player_burn_ticks, 100.0f);
		}
		sound_play_bowhit_at(a->x, a->y, a->z);
		a->active = 0;
		return;
	}
	if (block_t >= 0.0f) {
		arrow_stick(a, start, end, block_t, cell);
		return;
	}
	a->x = end[0];
	a->y = end[1];
	a->z = end[2];
	arrow_face_motion(a);
	{
		const int around = block_at(floor_to_int(a->x), floor_to_int(a->y), floor_to_int(a->z));
		const int in_water = is_fluid(around) && fluid_kind(around) == FLUID_WATER;
		if (is_fluid(around) && !in_water) a->flame = 1; /* lava sets it alight */
		f32 keep = powf(in_water ? ARROW_WATER_DRAG : ARROW_DRAG, ticks);
		a->vx *= keep;
		a->vy *= keep;
		a->vz *= keep;
		a->vy -= ARROW_GRAVITY * ticks;
		if (in_water) {
			int i;
			a->flame = 0; /* water puts it out */
			for (i = 0; i < 4; ++i) spawn_bubble(a->x - a->vx * 0.25f, a->y - a->vy * 0.25f, a->z - a->vz * 0.25f, a->vx, a->vy, a->vz);
		}
	}
	if (a->y < -64.0f) a->active = 0;
}

void arrows_update(f32 ticks)
{
	int i;
	for (i = 0; i < ARROW_MAX; ++i) {
		Arrow *a = &arrows[i];
		if (!a->active) continue;
		if (a->shake > 0.0f) a->shake -= ticks;
		if (!a->in_ground) {
			arrow_fly(a, ticks);
			continue;
		}
		/* Stuck: it falls again when the block it hit is gone, and expires after a minute. */
		if (block_at(a->gx, a->gy, a->gz) != a->block) {
			a->in_ground = 0;
			a->vx = (arrow_rand() - 0.5f) * 0.4f * arrow_rand();
			a->vy = (arrow_rand() - 0.5f) * 0.4f * arrow_rand();
			a->vz = (arrow_rand() - 0.5f) * 0.4f * arrow_rand();
			a->age = 0.0f;
			continue;
		}
		a->stuck += ticks;
		if (a->stuck >= ARROW_LIFE_TICKS) {
			a->active = 0;
			continue;
		}
		arrow_try_pickup(a);
	}
}

/* Model pixel point of the arrow to world space: bnb applies Rx(90) per side quad, translate(-4), scale, Rx(45), shake, Rz(pitch), Ry(yaw - 90). */
static void arrow_point(const Arrow *a, int side, const f32 p[3], f32 out[3])
{
	f32 x = p[0], y = p[1], z = p[2], t;
	f32 yaw_r = (a->yaw - 90.0f) / ARROW_DEG, pitch_r = a->pitch / ARROW_DEG;
	f32 shake_r = 0.0f;
	int k;
	for (k = 0; k < side; ++k) {
		t = y;
		y = -z;
		z = t;
	}
	x = (x - 4.0f) * ARROW_SCALE;
	y *= ARROW_SCALE;
	z *= ARROW_SCALE;
	t = y;
	y = y * 0.70710678f - z * 0.70710678f;
	z = t * 0.70710678f + z * 0.70710678f;
	if (a->shake > 0.0f) shake_r = -sinf(a->shake * 3.0f) * a->shake / ARROW_DEG;
	if (shake_r != 0.0f) {
		t = x;
		x = x * cosf(shake_r) - y * sinf(shake_r);
		y = t * sinf(shake_r) + y * cosf(shake_r);
	}
	t = x;
	x = x * cosf(pitch_r) - y * sinf(pitch_r);
	y = t * sinf(pitch_r) + y * cosf(pitch_r);
	t = x;
	x = x * cosf(yaw_r) + z * sinf(yaw_r);
	z = -t * sinf(yaw_r) + z * cosf(yaw_r);
	out[0] = a->x + x;
	out[1] = a->y + y;
	out[2] = a->z + z;
}

static void arrow_vertex(const Arrow *a, int side, f32 px, f32 py, f32 pz, f32 u, f32 v, GXColor colour)
{
	f32 p[3] = { px, py, pz }, w[3];
	arrow_point(a, side, p, w);
	world_vertex(w[0], w[1], w[2]);
	GX_Color4u8(colour.r, colour.g, colour.b, colour.a);
	GX_TexCoord2f32(u, v);
}

/* Six quads, as bnb: two end caps at x = -7 and four shaft sides turned 90 degrees apart. */
static void arrow_emit(const Arrow *a)
{
	GXColor light = light_color_at(floor_to_int(a->x), floor_to_int(a->y), floor_to_int(a->z));
	GXColor c = shade_colour(light, 1.0f, 0xFFFFFF);
	const f32 u0 = 0.0f, u1 = 0.15625f, v0 = 5.0f / 32.0f, v1 = 10.0f / 32.0f;
	const f32 su0 = 0.0f, su1 = 0.5f, sv0 = 0.0f, sv1 = 5.0f / 32.0f;
	int side;
	arrow_vertex(a, 0, -7.0f, -2.0f, -2.0f, u0, v0, c);
	arrow_vertex(a, 0, -7.0f, -2.0f, 2.0f, u1, v0, c);
	arrow_vertex(a, 0, -7.0f, 2.0f, 2.0f, u1, v1, c);
	arrow_vertex(a, 0, -7.0f, 2.0f, -2.0f, u0, v1, c);
	arrow_vertex(a, 0, -7.0f, 2.0f, -2.0f, u0, v0, c);
	arrow_vertex(a, 0, -7.0f, 2.0f, 2.0f, u1, v0, c);
	arrow_vertex(a, 0, -7.0f, -2.0f, 2.0f, u1, v1, c);
	arrow_vertex(a, 0, -7.0f, -2.0f, -2.0f, u0, v1, c);
	for (side = 1; side <= 4; ++side) {
		arrow_vertex(a, side, -8.0f, -2.0f, 0.0f, su0, sv0, c);
		arrow_vertex(a, side, 8.0f, -2.0f, 0.0f, su1, sv0, c);
		arrow_vertex(a, side, 8.0f, 2.0f, 0.0f, su1, sv1, c);
		arrow_vertex(a, side, -8.0f, 2.0f, 0.0f, su0, sv1, c);
	}
}

void arrows_draw(void)
{
	int i, drawn = 0;
	for (i = 0; i < ARROW_MAX; ++i) {
		const Arrow *a = &arrows[i];
		f32 dx, dz;
		if (!a->active) continue;
		dx = a->x - player_x;
		dz = a->z - player_z;
		if (dx * dx + dz * dz > MOB_DRAW_RANGE * MOB_DRAW_RANGE) continue;
		if (!drawn) {
			setup_mob_pipeline();
			GX_LoadTexObj(&arrow_tex, GX_TEXMAP0);
			drawn = 1;
		}
		GX_Begin(GX_QUADS, GX_VTXFMT6, 24);
		arrow_emit(a);
		GX_End();
	}
	if (drawn) {
		GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
		GX_SetZCompLoc(GX_TRUE);
	}
}
