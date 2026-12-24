#include "achievements.h"
#include "decor.h"
#include "stack_data.h"
#include "blockdata.h"
#include "blocks.h"
#include "container.h"
#include "farming.h"
#include "gameplay.h"
#include "hand.h"
#include "items.h"
#include "lighting.h"
#include "mobs.h"
#include "particles.h"
#include "sound.h"
#include "state.h"
#include "survival.h"
#include "world.h"
#include "world_edit.h"
#include "menu.h"
#include <stdlib.h>

static f32 random_unit(void) { return (f32)(rand() & 0x7FFF) / 32768.0f; }

static void drop_at(int x, int y, int z, int item, int count)
{
	if (survival_active && count > 0) spawn_entity_item((f32)x + 0.5f, (f32)y + 0.3f, (f32)z + 0.5f, item, count);
}

static void set_data(int x, int y, int z, int data)
{
	bdata_set(x, y, z, (u8)data);
	mark_neighbourhood_dirty(x, z);
}

static int pot_plant(int item)
{
	int i;
	for (i = 0; i < POT_PLANT_COUNT; ++i)
		if (item == pot_plants[i]) return i + 1;
	return 0;
}

int decor_usable(int block)
{
	return block == BLOCK_CAKE || block == BLOCK_CAULDRON || block == BLOCK_FLOWER_POT || block == BLOCK_ENDER_CHEST;
}

/* Whether the block answers a press with the held item: a cauldron and a flower pot leave a press they have no use for to the item. */
int decor_takes(int block, int x, int y, int z)
{
	int item = hand_item(), data;
	if (!decor_usable(block)) return 0;
	if (block != BLOCK_CAULDRON && block != BLOCK_FLOWER_POT) return 1;
	data = bdata_get(x, y, z);
	if (block == BLOCK_FLOWER_POT) return !data && inventory[hotbar_selection].count && pot_plant(item);
	return !inventory[hotbar_selection].count || item == ITEM_WATER_BUCKET || (data > 0 && (item == ITEM_GLASS_BOTTLE || is_leather_armor(item)));
}

void decor_use(int x, int y, int z)
{
	int block = block_at(x, y, z), data = bdata_get(x, y, z), item = hand_item();
	if (block == BLOCK_CAKE) {
		/* BlockCake: a slice is two points and 0.4 saturation, six slices in all */
		if (!survival_active || food >= FOOD_MAX) return; /* EntityPlayer.canEat: never in creative */
		{
			food += 2.0f;
			if (food > FOOD_MAX) food = FOOD_MAX;
			saturation += 0.4f;
			if (saturation > food) saturation = food;
		}
		if (data >= 5) set_block(x, y, z, BLOCK_AIR);
		else set_data(x, y, z, data + 1);
	} else if (block == BLOCK_CAULDRON) {
		if (item == ITEM_WATER_BUCKET && data < 3) {
			hand_item_becomes(ITEM_BUCKET);
			set_data(x, y, z, 3);
		} else if (is_leather_armor(item) && data > 0) {
			/* BlockCauldron: washing a piece takes a third of the water, dyed or not */
			inventory[hotbar_selection].tag = 0;
			set_data(x, y, z, data - 1);
			hand_swing();
		} else if (item == ITEM_GLASS_BOTTLE && data > 0) {
			if (survival_active) {
				if (inventory_give(ITEM_POTION, 1)) spawn_entity_item((f32)x + 0.5f, (f32)y + 1.5f, (f32)z + 0.5f, ITEM_POTION, 1);
				consume_hand_item();
			}
			set_data(x, y, z, data - 1);
		}
	} else if (block == BLOCK_FLOWER_POT) {
		int plant = pot_plant(item);
		if (data || !plant) return;
		set_data(x, y, z, plant);
		hand_swing();
		if (survival_active) consume_hand_item();
	} else if (block == BLOCK_ENDER_CHEST) {
		TileEntity *te;
		if (is_opaque(block_at(x, y + 1, z))) return;
		te = tile_open(ENDER_TILE_X, 0, ENDER_TILE_X, TILE_CHEST);
		if (te) container_open(UI_CHEST, te);
	}
}

int decor_use_item(int pressed)
{
	int item = hand_item(), block;
	if (!(pressed & IN_PLACE) || !target_valid) return 0;
	block = block_at(target_x, target_y, target_z);
	if (item == ITEM_DYE_BROWN && block == BLOCK_JUNGLE_LOG && place_y == target_y && block_at(place_x, place_y, place_z) == BLOCK_AIR) {
		/* ItemDye: cocoa beans set on the side of jungle wood grow a pod; the data holds the side the log is on */
		int dx = place_x - target_x, dz = place_z - target_z;
		int side = dx == 1 ? 0 : dx == -1 ? 1 : dz == 1 ? 2 : 3;
		set_block(place_x, place_y, place_z, BLOCK_COCOA);
		set_data(place_x, place_y, place_z, side);
		farm_register(place_x, place_y, place_z);
	} else if (item == ITEM_DYE_WHITE && block == BLOCK_COCOA && ((bdata_get(target_x, target_y, target_z) >> 2) & 3) < 2) {
		set_data(target_x, target_y, target_z, bdata_get(target_x, target_y, target_z) + 4);
	} else if (item == ITEM_DYE_WHITE && is_double_plant(block)) {
		/* BlockDoublePlant.func_149853_b: bone meal drops a copy of the tall flowers */
		int base = double_plant_upper(block) ? block - 1 : block;
		if (base == BLOCK_DOUBLE_TALLGRASS || base == BLOCK_LARGE_FERN) return 0;
		spawn_entity_item((f32)target_x + 0.5f, (f32)target_y + 0.3f, (f32)target_z + 0.5f, base, 1);
	} else {
		return 0;
	}
	if (item == ITEM_DYE_WHITE) spawn_bonemeal(target_x, target_y, target_z);
	hand_swing();
	if (survival_active) consume_hand_item();
	return 1;
}

static int room_at(int x, int y, int z)
{
	return y >= 0 && y < CHUNK_HEIGHT && replaceable_block(block_at(x, y, z));
}

/* BlockSkull.func_149965_a: three wither skulls along a T of soul sand bring the Wither. */
static void summon_wither(int x, int y, int z)
{
	int axis, middle, i;
	if (world_settings.difficulty == DIFFICULTY_PEACEFUL) return;
	for (axis = 0; axis < 2; ++axis)
		for (middle = -1; middle <= 1; ++middle) {
			int ax = axis == 0, az = axis == 1, cx = x + ax * middle, cz = z + az * middle;
			for (i = -1; i <= 1; ++i)
				if (block_at(cx + ax * i, y, cz + az * i) != BLOCK_SKULL_BLOCK_WITHER || block_at(cx + ax * i, y - 1, cz + az * i) != BLOCK_SOUL_SAND) break;
			if (i <= 1 || block_at(cx, y - 2, cz) != BLOCK_SOUL_SAND) continue;
			for (i = -1; i <= 1; ++i) {
				set_block(cx + ax * i, y, cz + az * i, BLOCK_AIR);
				set_block(cx + ax * i, y - 1, cz + az * i, BLOCK_AIR);
			}
			set_block(cx, y - 2, cz, BLOCK_AIR);
			achievement_unlock(ACH_SPAWN_WITHER);
			mobs_summon_wither(cx + 0.5f, (f32)(y - 2), cz + 0.5f);
			mobs_build_puffs(cx, y, cz);
			return;
		}
}

/* ItemSkull: on a floor it faces the placer, on a wall it looks out from it. It makes no sound. */
static int place_skull(int item)
{
	int block = BLOCK_SKULL_BLOCK_CREEPER + (item - ITEM_SKULL_CREEPER);
	int dx = place_x - target_x, dz = place_z - target_z;
	int wall = place_y == target_y && (dx || dz);
	if (!room_at(place_x, place_y, place_z) || place_y < target_y || !is_collidable(block_at(target_x, target_y, target_z))) return 1;
	set_block(place_x, place_y, place_z, (BlockId)block);
	set_data(place_x, place_y, place_z, wall ? 8 | (dz == 1 ? 2 : dz == -1 ? 3 : dx == -1 ? 4 : 5) : facing_to_player());
	hand_swing();
	if (survival_active) consume_hand_item();
	if (block == BLOCK_SKULL_BLOCK_WITHER) summon_wither(place_x, place_y, place_z);
	return 1;
}

int decor_place(int item, int pressed)
{
	int block;
	if (!(pressed & IN_PLACE)) return 0;
	if (item >= ITEM_SKULL_CREEPER && item <= ITEM_SKULL_ZOMBIE) return target_valid ? place_skull(item) : 1;
	if (item == ITEM_CAKE) block = BLOCK_CAKE;
	else if (item == ITEM_CAULDRON) block = BLOCK_CAULDRON;
	else if (item == ITEM_FLOWER_POT) block = BLOCK_FLOWER_POT;
	else if (item < ITEM_FIRST || item >= BLOCK2_FIRST) block = item;
	else return 0;
	if (block != BLOCK_CAKE && block != BLOCK_CAULDRON && block != BLOCK_FLOWER_POT && block != BLOCK_JACK_O_LANTERN && block != BLOCK_ENDER_CHEST && !(is_double_plant(block)) && !(block >= BLOCK_WHITE_CARPET && block <= BLOCK_BLACK_CARPET)) return 0;
	if (!room_at(place_x, place_y, place_z)) return 1;
	/* a carpet lies on anything that is there and can be walked over */
	if (block >= BLOCK_WHITE_CARPET && block <= BLOCK_BLACK_CARPET) {
		if (block_at(place_x, place_y - 1, place_z) == BLOCK_AIR) return 1;
	} else {
		if (block_overlaps_player(place_x, place_y, place_z)) return 1;
		if ((block == BLOCK_CAKE || block == BLOCK_FLOWER_POT) && !is_collidable(block_at(place_x, place_y - 1, place_z))) return 1;
	}
	if (is_double_plant(block)) {
		if (!room_at(place_x, place_y + 1, place_z) || !plant_ground_holds(block, block_at(place_x, place_y - 1, place_z))) return 1;
		set_block(place_x, place_y, place_z, (BlockId)block);
		set_block(place_x, place_y + 1, place_z, (BlockId)(block + 1));
	} else {
		set_block(place_x, place_y, place_z, (BlockId)block);
		if (block == BLOCK_JACK_O_LANTERN || block == BLOCK_ENDER_CHEST) set_data(place_x, place_y, place_z, facing_to_player());
	}
	sound_play_place(block);
	hand_swing();
	if (survival_active) consume_hand_item();
	return 1;
}

void decor_removed(int block, int x, int y, int z, int data)
{
	if (is_double_plant(block)) {
		int upper = double_plant_upper(block), other = upper ? y - 1 : y + 1;
		if (block_at(x, other, z) == (upper ? block - 1 : block + 1)) set_block(x, other, z, BLOCK_AIR);
	} else if (block == BLOCK_FLOWER_POT && data && data <= POT_PLANT_COUNT) {
		drop_at(x, y, z, pot_plants[data - 1], 1);
	} else if (block == BLOCK_COCOA) {
		drop_at(x, y, z, ITEM_DYE_BROWN, ((data >> 2) & 3) >= 2 ? 2 + (random_unit() < 0.5f) : 1);
	}
}

static int is_carpet(int block) { return block >= BLOCK_WHITE_CARPET && block <= BLOCK_BLACK_CARPET; }

int decor_needs_ground(int block)
{
	return block == BLOCK_CAKE || block == BLOCK_FLOWER_POT || block == BLOCK_COCOA || is_carpet(block);
}

int decor_supported(int block, int x, int y, int z)
{
	if (is_carpet(block)) return block_at(x, y - 1, z) != BLOCK_AIR;
	if (block == BLOCK_CAKE || block == BLOCK_FLOWER_POT) return is_collidable(block_at(x, y - 1, z));
	if (block == BLOCK_COCOA) {
		int side = bdata_get(x, y, z) & 3;
		return block_at(x + wall_dx[side], y, z + wall_dz[side]) == BLOCK_JUNGLE_LOG;
	}
	return -1;
}

int decor_unsupported_drop(int block)
{
	if (block == BLOCK_FLOWER_POT) return ITEM_FLOWER_POT;
	if (is_carpet(block)) return block;
	return BLOCK_AIR;
}

/* The head's box and faces: data is the face it looks to, with 8 on a wall. */
int skull_boxes(int block, unsigned data, ModelBox *out)
{
	static u16 faces[5][6][6];
	/* the face on the head's own right, for each way it can look */
	static const u8 right[6] = { 0, 0, 4, 5, 3, 2 };
	int kind = block - BLOCK_SKULL_BLOCK_CREEPER, f = (int)(data & 7u), d;
	if (f < 2 || f > 5) f = 2;
	if (!faces[0][2][0])
		for (d = 0; d < 5 * 6 * 6; ++d) {
			int k = d / 36, way = (d / 6) % 6, face = d % 6, part;
			part = face == 0 ? 0 : face == 1 ? 1 : face == way ? 2 : face == (way ^ 1) ? 3 : face == right[way] ? 4 : 5;
			faces[k][way][face] = (u16)(SKULL_TILE + k * 6 + part);
		}
	out[0] = block_def(block)->model[0];
	if (data & 8u) {
		out->min[1] = 4; out->max[1] = 12;
		if (f == 2) { out->min[2] = 0; out->max[2] = 8; }
		else if (f == 3) { out->min[2] = 8; out->max[2] = 16; }
		else if (f == 4) { out->min[0] = 8; out->max[0] = 16; }
		else { out->min[0] = 0; out->max[0] = 8; }
	}
	out->faces = faces[kind][f];
	out->flip = 64 | (1 << 3) | (1 << 5);
	return 1;
}
