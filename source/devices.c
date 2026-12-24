#include "devices.h"
#include "blockdata.h"
#include "blocks.h"
#include "gameplay.h"
#include "hand.h"
#include "items.h"
#include "lighting.h"
#include "redstone.h"
#include "signs.h"
#include "sound.h"
#include "state.h"
#include "world.h"
#include "world_edit.h"
#include <math.h>

#define BUTTON_TICKS 20 /* BlockButton.tickRate of the stone button */

/* Side the player looks toward: 0 west, 1 east, 2 north, 3 south. */
static int look_side(void)
{
	f32 dx = sinf(yaw), dz = cosf(yaw);
	if (fabsf(dx) >= fabsf(dz)) return dx > 0.0f ? 1 : 0;
	return dz > 0.0f ? 3 : 2;
}

/* Side of the placed cell that the clicked block is on, or -1 when a top or bottom face was clicked. */
static int clicked_side(void)
{
	int dx = place_x - target_x, dy = place_y - target_y, dz = place_z - target_z;
	if (dy) return -1;
	return dx == 1 ? 0 : dx == -1 ? 1 : dz == 1 ? 2 : dz == -1 ? 3 : -1;
}

/* 1 when the look ray met the clicked side face in its upper half. */
static int clicked_upper(int side)
{
	f32 dir = side < 2 ? sinf(yaw) * cosf(pitch) : cosf(yaw) * cosf(pitch), plane, y;
	plane = side < 2 ? (f32)(target_x + (side == 0 ? 1 : 0)) - player_x : (f32)(target_z + (side == 2 ? 1 : 0)) - player_z;
	if (fabsf(dir) < 0.0001f) return 0;
	y = player_y + plane / dir * sinf(pitch);
	return y - (f32)target_y > 0.5f;
}

int device_item_block(int item)
{
	if (item == ITEM_WOODEN_DOOR) return BLOCK_OAK_DOOR;
	if (item == ITEM_IRON_DOOR) return BLOCK_IRON_DOOR;
	return BLOCK_AIR;
}

static int free_cell(int x, int y, int z, int solid)
{
	return y >= 0 && y < CHUNK_HEIGHT && replaceable_block(block_at(x, y, z)) && !(solid && block_overlaps_player(x, y, z));
}

static void placed(int block)
{
	mark_neighbourhood_dirty(place_x, place_z);
	if (!is_door(block) && block != BLOCK_SIGN_STANDING && block != BLOCK_SIGN_WALL) sound_play_place(block); /* ItemDoor and ItemSign set their blocks without a sound */
	hand_swing();
	if (survival_active) consume_hand_item();
}

/* The data is set before the block, so the support check that follows a change reads it. */
static void put(int x, int y, int z, int block, int data)
{
	bdata_set(x, y, z, (u8)data);
	set_block(x, y, z, (BlockId)block);
}

int device_place(int block)
{
	int side = clicked_side(), data;
	if (is_door(block)) {
		/* the plate is on the player's side of the cell */
		f32 dx = sinf(yaw), dz = cosf(yaw);
		data = (fabsf(dx) >= fabsf(dz) ? (dx > 0.0f ? 0 : 1) : (dz > 0.0f ? 2 : 3)) * 4;
		if (place_y + 1 >= CHUNK_HEIGHT || !solid_at(place_x, place_y - 1, place_z) || !free_cell(place_x, place_y, place_z, 1) || !free_cell(place_x, place_y + 1, place_z, 1)) return 1;
		put(place_x, place_y, place_z, block, data);
		put(place_x, place_y + 1, place_z, block, data | 1);
		placed(block);
		return 1;
	}
	if (block == BLOCK_TRAPDOOR) {
		if (side < 0 || !solid_at(target_x, target_y, target_z)) return 1;
		data = side | (clicked_upper(side) ? 8 : 0);
		if (!free_cell(place_x, place_y, place_z, 1)) return 1;
	} else if (block == BLOCK_FENCE_GATE) {
		data = look_side();
		if (!solid_at(place_x, place_y - 1, place_z) || !free_cell(place_x, place_y, place_z, 1)) return 1;
	} else if (block == BLOCK_STONE_BUTTON) {
		data = side;
		if (side < 0 || !solid_at(target_x, target_y, target_z) || !free_cell(place_x, place_y, place_z, 0)) return 1;
	} else if (block == BLOCK_SIGN_STANDING) {
		/* a click on a side hangs the sign on the wall; on top it stands, turned to the player in sixteen steps */
		if (!solid_at(target_x, target_y, target_z) || place_y < target_y || !free_cell(place_x, place_y, place_z, 0)) return 1;
		if (side >= 0) {
			block = BLOCK_SIGN_WALL;
			data = side;
		} else data = floor_to_int((yaw + 3.14159265f) * (16.0f / 6.28318531f) + 0.5f) & 15;
		put(place_x, place_y, place_z, block, data);
		placed(block);
		sign_placed(place_x, place_y, place_z);
		return 1;
	} else {
		return 0;
	}
	put(place_x, place_y, place_z, block, data);
	placed(block);
	return 1;
}

int device_usable(int block)
{
	return block == BLOCK_OAK_DOOR || block == BLOCK_TRAPDOOR || block == BLOCK_FENCE_GATE || block == BLOCK_STONE_BUTTON;
}

/* Sets the open state of a door (both halves), trapdoor or fence gate. Returns 1 when it changed. */
int device_set_open(int x, int y, int z, int open)
{
	int block = block_at(x, y, z), bit = is_door(block) ? 2 : 4, data;
	if (!is_door(block) && block != BLOCK_TRAPDOOR && block != BLOCK_FENCE_GATE) return 0;
	data = bdata_get(x, y, z);
	if (!(data & bit) == !open) return 0;
	bdata_set(x, y, z, (u8)(data ^ bit));
	if (is_door(block)) {
		int other = data & 1 ? y - 1 : y + 1;
		if (block_at(x, other, z) == block) bdata_set(x, other, z, (u8)(bdata_get(x, other, z) ^ bit));
	}
	mark_neighbourhood_dirty(x, z);
	sound_play_door((f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f);
	return 1;
}

void device_use(int x, int y, int z)
{
	int block = block_at(x, y, z), data = bdata_get(x, y, z);
	if (block == BLOCK_STONE_BUTTON) {
		redstone_press_button(x, y, z, BUTTON_TICKS);
		return;
	}
	if (block == BLOCK_FENCE_GATE && !(data & 4)) {
		/* BlockFenceGate.onBlockActivated: a gate opened from behind swings the other way, away from the player */
		if (look_side() == ((data & 3) ^ 1)) bdata_set(x, y, z, (u8)(data ^ 1));
	}
	device_set_open(x, y, z, !(data & (is_door(block) ? 2 : 4)));
}

int device_collides(int block, int x, int y, int z)
{
	return block != BLOCK_FENCE_GATE || !(bdata_get(x, y, z) & 4);
}

int device_supported(int block, int x, int y, int z)
{
	int side = bdata_get(x, y, z) & 3;
	if (is_door(block)) {
		/* the upper half needs the lower one; the lower half needs solid ground and the upper half */
		if (bdata_get(x, y, z) & 1) return block_at(x, y - 1, z) == block;
		return solid_at(x, y - 1, z) && block_at(x, y + 1, z) == block;
	}
	if (block == BLOCK_TRAPDOOR || block == BLOCK_STONE_BUTTON || block == BLOCK_SIGN_WALL) return solid_at(x + wall_dx[side], y, z + wall_dz[side]);
	if (block == BLOCK_SIGN_STANDING) return solid_at(x, y - 1, z);
	return -1;
}
