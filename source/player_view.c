/* EntityRenderer.orientCamera and RenderPlayer: where the camera goes, and how the player's own body stands. */
#include "player_view.h"
#include "stack_data.h"
#include "arrows.h"
#include "blocks.h"
#include "boats.h"
#include "carts.h"
#include "effects.h"
#include "gameplay.h"
#include "hand.h"
#include "items.h"
#include "mob_models.h"
#include "mobs.h"
#include "state.h"
#include "survival.h"
#include "world.h"
#include <math.h>

#define CAMERA_DISTANCE 4.0f
#define CAMERA_CLEAR 0.2f /* kept off any wall it is pulled in by */

int view_mode;

static PlayerPose pose;
static f32 last_x, last_z;
static f32 saved[5];
static int moved;

static f32 wrap_angle(f32 a)
{
	while (a > PI) a -= 2.0f * PI;
	while (a < -PI) a += 2.0f * PI;
	return a;
}

void view_cycle(void)
{
	view_mode = (view_mode + 1) % VIEW_COUNT;
}

/* EntityLivingBase: the limbs swing with the ground covered, and the body turns after the way walked, never far from the look. */
void player_view_update(f32 ticks)
{
	f32 dx = player_x - last_x, dz = player_z - last_z, moved_by = sqrtf(dx * dx + dz * dz), per_tick, amount, turn, target = pose.body_yaw, off;
	last_x = player_x;
	last_z = player_z;
	if (ticks <= 0.0f) return;
	if (moved_by > 8.0f) { moved_by = 0.0f; pose.body_yaw = yaw; } /* a teleport is not a stride */
	per_tick = moved_by / ticks;
	amount = per_tick * 4.0f;
	if (amount > 1.0f) amount = 1.0f;
	pose.walk_amount += (amount - pose.walk_amount) * fminf(0.4f * ticks, 1.0f);
	pose.walk += pose.walk_amount * ticks;
	pose.age += ticks;
	if (per_tick > 0.02f) {
		target = atan2f(dx, dz);
		/* walking backwards keeps the body facing forwards */
		if (fabsf(wrap_angle(target - yaw)) > PI * 0.55f) target = wrap_angle(target + PI);
	}
	if (hand_swing_amount() > 0.0f) target = yaw;
	turn = wrap_angle(target - pose.body_yaw) * fminf(0.3f * ticks, 1.0f);
	pose.body_yaw = wrap_angle(pose.body_yaw + turn);
	off = wrap_angle(yaw - pose.body_yaw);
	if (off > 0.87f) pose.body_yaw = wrap_angle(yaw - 0.87f);
	if (off < -0.87f) pose.body_yaw = wrap_angle(yaw + 0.87f);
}

/* How far the camera may go from the eye along a direction before a solid block, as the eight rays of orientCamera keep it out of walls. */
static f32 camera_reach(f32 dx, f32 dy, f32 dz)
{
	f32 d;
	for (d = 0.1f; d <= CAMERA_DISTANCE; d += 0.1f) {
		f32 x = player_x + dx * d, y = player_y + dy * d, z = player_z + dz * d;
		int k;
		for (k = 0; k < 8; ++k) {
			int block = block_at(floor_to_int(x + ((k & 1) ? CAMERA_CLEAR : -CAMERA_CLEAR)), floor_to_int(y + ((k & 2) ? CAMERA_CLEAR : -CAMERA_CLEAR)), floor_to_int(z + ((k & 4) ? CAMERA_CLEAR : -CAMERA_CLEAR)));
			if (is_solid(block) && !is_model(block)) return d - 0.1f;
		}
	}
	return CAMERA_DISTANCE;
}

void camera_begin(void)
{
	f32 cp, dx, dy, dz, reach;
	moved = 0;
	if (view_mode == VIEW_FIRST || spectator_mode || player_sleeping()) return;
	saved[0] = player_x; saved[1] = player_y; saved[2] = player_z; saved[3] = yaw; saved[4] = pitch;
	moved = 1;
	if (view_mode == VIEW_FRONT) {
		yaw = wrap_angle(yaw + PI);
		pitch = -pitch;
	}
	cp = cosf(pitch);
	dx = -sinf(yaw) * cp;
	dy = -sinf(pitch);
	dz = -cosf(yaw) * cp;
	reach = camera_reach(dx, dy, dz);
	player_x += dx * reach;
	player_y += dy * reach;
	player_z += dz * reach;
}

void camera_end(void)
{
	if (!moved) return;
	player_x = saved[0]; player_y = saved[1]; player_z = saved[2]; yaw = saved[3]; pitch = saved[4];
	moved = 0;
}

/* The sheet row pair of a worn piece, -1 for nothing drawn as armour. */
static int material_of(int slot)
{
	int item = armor[slot].count ? armor[slot].item : 0;
	switch (item) {
	case ITEM_LEATHER_HELMET: case ITEM_LEATHER_CHESTPLATE: case ITEM_LEATHER_LEGGINGS: case ITEM_LEATHER_BOOTS: return 0;
	case ITEM_CHAINMAIL_HELMET: case ITEM_CHAINMAIL_CHESTPLATE: case ITEM_CHAINMAIL_LEGGINGS: case ITEM_CHAINMAIL_BOOTS: return 1;
	case ITEM_IRON_HELMET: case ITEM_IRON_CHESTPLATE: case ITEM_IRON_LEGGINGS: case ITEM_IRON_BOOTS: return 2;
	case ITEM_GOLD_HELMET: case ITEM_GOLD_CHESTPLATE: case ITEM_GOLD_LEGGINGS: case ITEM_GOLD_BOOTS: return 3;
	case ITEM_DIAMOND_HELMET: case ITEM_DIAMOND_CHESTPLATE: case ITEM_DIAMOND_LEGGINGS: case ITEM_DIAMOND_BOOTS: return 4;
	default: return -1;
	}
}

/* What the player wears and holds. */
static PlayerPose dressed(void)
{
	PlayerPose p = pose;
	int i, item;
	p.invisible = effect_amp(FX_INVIS) >= 0;
	item = inventory[hotbar_selection].count ? inventory[hotbar_selection].item : hand_item();
	p.held = item;
	p.held_wear = inventory[hotbar_selection].count ? inventory[hotbar_selection].wear : 0;
	p.held_tag = inventory[hotbar_selection].count ? inventory[hotbar_selection].tag : 0;
	p.held_ench = inventory[hotbar_selection].count ? inventory[hotbar_selection].ench : NULL;
	for (i = 0; i < 4; ++i) p.armour[i] = (s8)material_of(i);
	for (i = 0; i < 4; ++i) p.dye[i] = armor[i].count && is_leather_armor(armor[i].item) && leather_dyed(armor[i].tag) ? leather_rgb(armor[i].tag) : 0;
	p.head_block = 0;
	if (armor[0].count && armor[0].item == BLOCK_PUMPKIN) p.head_block = BLOCK_PUMPKIN;
	if (armor[0].count && armor[0].item >= ITEM_SKULL_CREEPER && armor[0].item <= ITEM_SKULL_ZOMBIE) p.head_block = BLOCK_SKULL_BLOCK_CREEPER + armor[0].item - ITEM_SKULL_CREEPER;
	return p;
}

void player_view_draw(void)
{
	PlayerPose p;
	if (!moved) return; /* the body is only seen from outside */
	p = dressed();
	p.x = saved[0];
	p.y = saved[1] - PLAYER_EYE_HEIGHT;
	p.z = saved[2];
	p.head_turn = wrap_angle(pose.body_yaw - saved[3]);
	p.head_pitch = saved[4];
	p.swing = hand_swing_amount();
	p.sneaking = (u8)player_sneaking();
	p.riding = (u8)(mobs_riding() || boats_riding() || carts_riding());
	p.blocking = (u8)player_blocking();
	p.aiming = bow_charge() > 0.0f;
	draw_player_model(&p);
}

/* In the inventory: across and up are how far the cursor lies to the left of and above the look, as GuiInventory's arc tangents. The body turns by half of what the head does. */
void player_view_portrait(f32 x, f32 y, f32 z, f32 unit_x, f32 unit_y, f32 across, f32 up)
{
	const f32 twenty = 20.0f * PI / 180.0f;
	PlayerPose p = dressed();
	p.x = p.y = p.z = p.walk_amount = p.swing = 0.0f;
	p.body_yaw = -across * twenty;
	p.head_turn = across * twenty;
	p.head_pitch = up * twenty;
	draw_player_model_flat(&p, x, y, z, unit_x, unit_y, -up * 20.0f);
}

/* RenderFish: out to the right and ahead of the body */
int player_view_rod_tip(f32 out[3])
{
	if (!moved) return 0;
	out[0] = saved[0] - cosf(pose.body_yaw) * 0.35f + sinf(pose.body_yaw) * 0.8f;
	out[1] = saved[1] - 0.45f;
	out[2] = saved[2] + sinf(pose.body_yaw) * 0.35f + cosf(pose.body_yaw) * 0.8f;
	return 1;
}
