#include "blockticks.h"
#include "progress.h"
#include "redstone.h"
#include "achievements.h"
#include "lighting.h"
#include "items.h"
#include "enchant.h"
#include "devices.h"
#include "blocks.h"
#include "container.h"
#include "effects.h"
#include "recipes.h"
#include "farming.h"
#include "blockdata.h"
#include "gameplay.h"
#include "mobs.h"
#include "particles.h"
#include "sound.h"
#include "state.h"
#include "survival.h"
#include "world.h"
#include "world_edit.h"

/* Entity types, generated from entity_list.h in enum order. */
#define EDEF(...) { __VA_ARGS__ }
#define ENTITY_ENTRY(id, def) [ENTITY_##id] = def,
static const EntityDef entity_defs[ENTITY_COUNT] = {
#include "entity_list.h"
};
#undef ENTITY_ENTRY
#undef EDEF

/* Non-block item table, generated from item_list.h in enum order. Entry i holds item ITEM_FIRST + i. */
#define IDEF(...) { __VA_ARGS__ }
#define ITEM_ENTRY(id, def) [ITEM_##id - ITEM_FIRST] = def,
static const ItemDef item_defs[ITEM_COUNT - ITEM_FIRST] = {
#include "item_list.h"
};
#undef ITEM_ENTRY
#undef IDEF

/* Definition for a non-block item. Unknown ids and block items get an all-zero entry. */
const ItemDef *item_def(int item)
{
	static const ItemDef none;
	if (item < ITEM_FIRST || item >= ITEM_COUNT) return &none;
	return &item_defs[item - ITEM_FIRST];
}

/* Block items keep their Block id and draw from the block atlas. */
int is_block_item(int item)
{
	return is_block_id(item);
}

/* Most a single stack of this item can hold, or 0 for an unknown id. */
int item_stack_max(int item)
{
	if (is_block_item(item)) return ITEM_STACK_MAX;
	return item_def(item)->stack_max;
}

/* Definition for an entity type. Unknown types get an all-zero entry that carries nothing and draws nothing. */
const EntityDef *entity_def(int kind)
{
	static const EntityDef none;
	if (kind < 0 || kind >= ENTITY_COUNT) return &none;
	return &entity_defs[kind];
}

int block_overlaps_player(int x, int y, int z)
{
	f32 feet = player_y - PLAYER_EYE_HEIGHT;
	return player_x + PLAYER_RADIUS > x && player_x - PLAYER_RADIUS < x + 1.0f &&
		feet + PLAYER_HEIGHT > y && feet < y + 1.0f &&
		player_z + PLAYER_RADIUS > z && player_z - PLAYER_RADIUS < z + 1.0f;
}

/* Slab or stair variant for a click. A slab placed under a block is its top half. Stairs put the high side away from the player's look direction, so the low side is nearest. Returns BLOCK_AIR if the target is not collidable. */
static int shape_for_placement(int item)
{
	int dy = place_y - target_y;
	int top = dy == -1;
	f32 dx, dz;
	int facing;
	if (!is_collidable(block_at(target_x, target_y, target_z))) return BLOCK_AIR;
	if (!(block_def(item)->flags & BF_STAIRS)) return item + top;
	dx = sinf(yaw);
	dz = cosf(yaw);
	if (fabsf(dx) >= fabsf(dz)) facing = dx > 0.0f ? 1 : 0;
	else facing = dz > 0.0f ? 3 : 2;
	return item + facing * 2 + top;
}

/* Wall variant of a wall item (torch, ladder or vine) for the targeted face, or BLOCK_AIR if it cannot hang there. */
int block_for_placement(int item)
{
	int dx = place_x - target_x, dy = place_y - target_y, dz = place_z - target_z;
	int side;
	if (is_shape_item(item)) return shape_for_placement(item);
	if ((block_def(item)->flags & BF_STANDS) && dy == 1 && !dx && !dz) return torch_floor_ok(block_at(target_x, target_y, target_z)) ? item : BLOCK_AIR;
	if (dy || !wall_holds(item, block_at(target_x, target_y, target_z))) return BLOCK_AIR;
	if (dx == 1) side = 0;
	else if (dx == -1) side = 1;
	else if (dz == 1) side = 2;
	else if (dz == -1) side = 3;
	else return BLOCK_AIR;
	return wall_variant(item, side);
}

int survival_active;

int survival_peaceful;

ItemStack inventory[INVENTORY_SLOTS];

int hotbar_selection;

int inventory_open;

ItemStack held_stack;

f32 health = HEALTH_MAX;

f32 food = FOOD_MAX;

f32 exhaustion;

f32 saturation = 5.0f;

/* Worn armour: helmet, chestplate, leggings, boots. */
ItemStack armor[4];

f32 heal_timer;

f32 starve_timer;

f32 fall_peak;

Entity entities[ENTITY_MAX];

u32 experience;

f32 break_progress;

f32 break_total;

int break_x, break_y, break_z;

/* Vanilla hardness in seconds-per-factor units. Returns -1 for blocks that cannot be broken. */
f32 block_hardness(int block)
{
	return block_def(block)->hardness;
}

/* The block in the hotbar slot, or BLOCK_AIR when the slot is empty or holds a non-block item. The door items place their door blocks. */
int hand_block(void)
{
	const ItemStack *stack = &inventory[hotbar_selection];
	if (!stack->count) return BLOCK_AIR;
	if (device_item_block(stack->item) != BLOCK_AIR) return device_item_block(stack->item);
	return is_block_item(stack->item) ? stack->item : BLOCK_AIR;
}

/* The item id in the hotbar slot, or 0 when it is empty. Blocks keep their block id. */
int hand_item(void)
{
	const ItemStack *stack = &inventory[hotbar_selection];
	return stack->count ? stack->item : 0;
}

/* The mob kind the hotbar spawn egg spawns, or -1 when the hotbar item is not an egg. */
int item_egg_kind(int item)
{
	switch (item) {
	case ITEM_SPAWN_EGG_PIG: return MOB_PIG;
	case ITEM_SPAWN_EGG_COW: return MOB_COW;
	case ITEM_SPAWN_EGG_SHEEP: return MOB_SHEEP;
	case ITEM_SPAWN_EGG_CHICKEN: return MOB_CHICKEN;
	case ITEM_SPAWN_EGG_ZOMBIE: return MOB_ZOMBIE;
	case ITEM_SPAWN_EGG_SKELETON: return MOB_SKELETON;
	case ITEM_SPAWN_EGG_CREEPER: return MOB_CREEPER;
	case ITEM_SPAWN_EGG_SPIDER: return MOB_SPIDER;
	case ITEM_SPAWN_EGG_WOLF: return MOB_WOLF;
	case ITEM_SPAWN_EGG_OCELOT: return MOB_OCELOT;
	case ITEM_SPAWN_EGG_ENDERMAN: return MOB_ENDERMAN;
	case ITEM_SPAWN_EGG_CAVE_SPIDER: return MOB_CAVE_SPIDER;
	case ITEM_SPAWN_EGG_SILVERFISH: return MOB_SILVERFISH;
	case ITEM_SPAWN_EGG_ZOMBIE_PIGMAN: return MOB_PIGZOMBIE;
	case ITEM_SPAWN_EGG_SQUID: return MOB_SQUID;
	case ITEM_SPAWN_EGG_MOOSHROOM: return MOB_MUSHROOM_COW;
	case ITEM_SPAWN_EGG_BAT: return MOB_BAT;
	case ITEM_SPAWN_EGG_SLIME: return MOB_SLIME;
	case ITEM_SPAWN_EGG_MAGMA_CUBE: return MOB_MAGMA_CUBE;
	case ITEM_SPAWN_EGG_GHAST: return MOB_GHAST;
	case ITEM_SPAWN_EGG_BLAZE: return MOB_BLAZE;
	case ITEM_SPAWN_EGG_VILLAGER: return MOB_VILLAGER;
	case ITEM_SPAWN_EGG_HORSE: return MOB_HORSE;
	case ITEM_SPAWN_EGG_WITCH: return MOB_WITCH;
	case ITEM_SPAWN_EGG_GIANT: return MOB_GIANT;
	case ITEM_SPAWN_EGG_WITHER: return MOB_WITHER;
	case ITEM_SPAWN_EGG_ENDER_DRAGON: return MOB_ENDER_DRAGON;
	case ITEM_SPAWN_EGG_ENDER_CRYSTAL: return MOB_ENDER_CRYSTAL;
	case ITEM_SPAWN_EGG_WITHER_SKELETON: return MOBS_EGG_WITHER_SKELETON;
	case ITEM_SPAWN_EGG_SKELETON_HORSE: return MOBS_EGG_SKELETON_HORSE;
	case ITEM_SPAWN_EGG_ZOMBIE_HORSE: return MOBS_EGG_ZOMBIE_HORSE;
	default: return -1;
	}
}

int hand_spawn_egg(void)
{
	const ItemStack *stack = &inventory[hotbar_selection];
	return stack->count ? item_egg_kind(stack->item) : -1;
}

/* Adds as much of count as fits, merging into existing stacks first. Returns the amount that did not fit. */
static int inventory_add_stack(const ItemStack *proto, int count)
{
	int i, item = proto->item, stack_max = item_stack_max(item), plain = !ench_count(proto);
	for (i = 0; i < INVENTORY_SLOTS && count > 0; ++i) {
		ItemStack *stack = &inventory[i];
		if (stack->count && plain && stack_max > 1 && stack->item == item && stack->wear == proto->wear && stack->name == proto->name && stack->tag == proto->tag && !ench_count(stack) && stack->count < stack_max) {
			int room = stack_max - stack->count;
			int move = count < room ? count : room;
			stack->count = (u8)(stack->count + move);
			count -= move;
		}
	}
	for (i = 0; i < INVENTORY_SLOTS && count > 0; ++i) {
		ItemStack *stack = &inventory[i];
		if (!stack->count) {
			int move = count < stack_max ? count : stack_max;
			*stack = *proto;
			stack->count = (u8)move;
			count -= move;
		}
	}
	return count;
}

static int inventory_add(int item, int count, int wear)
{
	ItemStack proto = { 0 };
	proto.item = (u16)item;
	proto.wear = (u8)wear;
	return inventory_add_stack(&proto, count);
}

/* Adds items to the inventory. Returns the amount that did not fit. */
int inventory_give(int item, int count)
{
	return inventory_add(item, count, 0);
}

int inventory_give_stack(const ItemStack *stack)
{
	return inventory_add_stack(stack, stack->count);
}

/* The enchantments and anvil price of an item entity follow its stack. */
static void entity_from_stack(Entity *e, const ItemStack *stack)
{
	e->item = stack->item;
	e->wear = stack->wear;
	e->repair = stack->repair;
	e->name = stack->name;
	e->tag = stack->tag;
	memcpy(e->ench, stack->ench, sizeof e->ench);
}

/* Total of an item across the inventory. */
int inventory_count(int item)
{
	int i, total = 0;
	for (i = 0; i < INVENTORY_SLOTS; ++i) {
		if (inventory[i].count && inventory[i].item == item) total += inventory[i].count;
	}
	return total;
}

/* Removes one of an item from the first slot that has it, as consumeInventoryItem. Returns 1 when one was taken. */
int inventory_take(int item)
{
	int i;
	for (i = 0; i < INVENTORY_SLOTS; ++i) {
		ItemStack *stack = &inventory[i];
		if (stack->count && stack->item == item) {
			--stack->count;
			if (!stack->count) { memset(stack, 0, sizeof *stack); }
			selected_block = hand_block();
			return 1;
		}
	}
	return 0;
}

void consume_hand_item(void)
{
	ItemStack *stack = &inventory[hotbar_selection];
	if (stack->count) { stat_item(stack->item, BY_USED, 1); --stack->count; }
	if (!stack->count) { memset(stack, 0, sizeof *stack); }
	selected_block = hand_block();
}

void hand_item_becomes(int item)
{
	ItemStack *stack = &inventory[hotbar_selection];
	if (!survival_active) return;
	consume_hand_item();
	if (!stack->count) {
		stack->item = (u16)item;
		stack->count = 1;
		selected_block = hand_block();
	} else if (inventory_give(item, 1)) spawn_entity_item(player_x, player_y - PLAYER_EYE_HEIGHT, player_z, item, 1);
}

/* Small xorshift generator for the throw of a drop. Returns values in [0, 1). */
static u32 entity_seed = 0x6C8E9CF5u;

static f32 entity_random(void)
{
	entity_seed ^= entity_seed << 13;
	entity_seed ^= entity_seed >> 17;
	entity_seed ^= entity_seed << 5;
	return (f32)(entity_seed & 0xffffffu) / 16777216.0f;
}

static Entity *spawn_entity(EntityKind kind, f32 x, f32 y, f32 z)
{
	int i;
	for (i = 0; i < ENTITY_MAX; ++i) {
		Entity *e = &entities[i];
		if (e->active) continue;
		memset(e, 0, sizeof(*e));
		e->kind = (u8)kind;
		e->x = x;
		e->y = y;
		e->z = z;
		e->spin = entity_random() * 360.0f;
		e->active = 1;
		return e;
	}
	return 0;
}

/* A new drop: EntityItem's constructor throws it up 0.2 a tick and up to 0.1 sideways. */
void spawn_entity_item(f32 x, f32 y, f32 z, int item, int count)
{
	Entity *e;
	if (item == BLOCK_AIR || item_stack_max(item) <= 0 || count <= 0) return;
	e = spawn_entity(ENTITY_ITEM, x, y, z);
	if (!e) return;
	e->item = (u16)item;
	e->count = (u32)count;
	e->vx = entity_random() * 0.2f - 0.1f;
	e->vy = 0.2f;
	e->vz = entity_random() * 0.2f - 0.1f;
}

/* A stack leaving the player's hands: it flies where the player looks and can be picked up again after two seconds, as EntityPlayer.dropPlayerItemWithRandomChoice. */
void drop_stack(const ItemStack *stack)
{
	Entity *e;
	if (!stack->count) return;
	stat_add(STAT_DROP, stack->count);
	e = spawn_entity(ENTITY_ITEM, player_x, player_y - 0.3f, player_z);
	if (!e) return;
	entity_from_stack(e, stack);
	e->count = stack->count;
	e->vx = sinf(yaw) * cosf(pitch) * 0.3f;
	e->vy = sinf(pitch) * 0.3f + 0.1f;
	e->vz = cosf(yaw) * cosf(pitch) * 0.3f;
	e->age = ENTITY_PICKUP_DELAY - 2.0f;
}

/* What the player loses at death lands where they fell, tools as worn as they were. */
static void spill_stack(const ItemStack *stack)
{
	Entity *e;
	if (!stack->count) return;
	e = spawn_entity(ENTITY_ITEM, player_x, player_y - PLAYER_EYE_HEIGHT, player_z);
	if (!e) return;
	entity_from_stack(e, stack);
	e->count = stack->count;
	e->vx = entity_random() * 0.2f - 0.1f;
	e->vy = 0.2f;
	e->vz = entity_random() * 0.2f - 0.1f;
}

/* A stack thrown from a point with a given motion, as a fish comes out of the water. */
void spawn_entity_flung(f32 x, f32 y, f32 z, const ItemStack *stack, f32 vx, f32 vy, f32 vz)
{
	Entity *e = spawn_entity(ENTITY_ITEM, x, y, z);
	if (!e) return;
	entity_from_stack(e, stack);
	e->count = stack->count;
	e->vx = vx;
	e->vy = vy;
	e->vz = vz;
}

/* TextureCompass and TextureClock where there is no sky to go by: each tick the hand heads for a place picked at random, with the swing it has. In turns, 0 to 1. */
static f32 lost_needle(int which)
{
	static struct { f32 at, speed; } hand[2];
	static u64 last;
	const u64 now = gettime(), beat = millisecs_to_ticks(50);
	int n = 0, i;
	if (now - last > 10 * beat) last = now - beat;
	for (; now - last >= beat && n < 10; ++n) {
		last += beat;
		for (i = 0; i < 2; ++i) {
			f32 off = (f32)rand() / ((f32)RAND_MAX + 1.0f) - hand[i].at;
			if (off < -0.5f) off += 1.0f;
			else if (off >= 0.5f) off -= 1.0f;
			if (i == 0) off = fmaxf(-1.0f / (2.0f * PI), fminf(1.0f / (2.0f * PI), off)); /* the compass counts in radians and stops at one */
			hand[i].speed = (hand[i].speed + off * 0.1f) * 0.8f;
			hand[i].at += hand[i].speed;
			hand[i].at -= floorf(hand[i].at);
		}
	}
	return hand[which].at;
}

/* The item whose picture stands for this one right now: a compass needle points to the world spawn (TextureCompass), wherever the player's bed is, and a clock turns with the day (TextureClock). */
int item_icon(int item)
{
	int k;
	if (!has_sky() && (item == ITEM_COMPASS || item == ITEM_CLOCK)) {
		k = (int)(lost_needle(item == ITEM_CLOCK) * 16.0f) & 15;
		return !k ? item : (item == ITEM_CLOCK ? ITEM_CLOCK_1 : ITEM_COMPASS_1) + k - 1;
	}
	if (item == ITEM_COMPASS) {
		f32 angle = yaw + PI * 0.5f + atan2f(spawn_z - player_z, spawn_x - player_x);
		k = floor_to_int(angle / (2.0f * PI) * 16.0f + 0.5f) & 15;
		return k ? ITEM_COMPASS_1 + k - 1 : item;
	}
	if (item == ITEM_CLOCK) {
		k = floor_to_int((day_phase() + 0.75f) * 16.0f) & 15;
		return k ? ITEM_CLOCK_1 + k - 1 : item;
	}
	return item;
}

/* The level a total of experience points reaches: 2 level + 7 points to climb to the next below 16, 5 level - 38 below 31, 9 level - 158 after. */
static int level_of(u32 total)
{
	int level = 0;
	for (;;) {
		u32 need = level < 16 ? (u32)(2 * level + 7) : level < 31 ? (u32)(5 * level - 38) : (u32)(9 * level - 158);
		if (total < need) return level;
		total -= need;
		++level;
	}
}

/* Experience points it takes to reach a level from nothing. */
static u32 total_for_level(int level)
{
	u32 total = 0;
	int i;
	for (i = 0; i < level; ++i) total += i < 16 ? (u32)(2 * i + 7) : i < 31 ? (u32)(5 * i - 38) : (u32)(9 * i - 158);
	return total;
}

int player_level(void)
{
	return level_of(experience);
}

/* EntityPlayer.addExperienceLevel with a negative count: whole levels go, the bar stays as full as it was. */
void player_take_levels(int levels)
{
	int level = level_of(experience), left = level - levels;
	u32 into = experience - total_for_level(level), span = total_for_level(level + 1) - total_for_level(level);
	if (left < 0) {
		experience = 0;
		return;
	}
	experience = total_for_level(left) + (u32)((f32)into / (f32)span * (f32)(total_for_level(left + 1) - total_for_level(left)));
}

/* Experience gained. Every fifth level reached sounds random.levelup, at most once in 100 ticks (5 seconds), as EntityPlayer.addExperienceLevel does. */
static void add_experience(u32 points)
{
	static u64 last_sound;
	int before = level_of(experience), after;
	experience += points;
	after = level_of(experience);
	if (after > before && after % 5 == 0 && (!last_sound || gettime() - last_sound > millisecs_to_ticks(5000))) {
		sound_play_levelup(after);
		last_sound = gettime();
	}
}

/* A new orb: EntityXPOrb's constructor, twice the throw of an item. With no free slot the experience is granted at once. */
void spawn_entity_xp(f32 x, f32 y, f32 z, int xp)
{
	Entity *e;
	if (xp <= 0) return;
	e = spawn_entity(ENTITY_XP, x, y, z);
	if (!e) {
		add_experience((u32)xp);
		return;
	}
	e->xp = (u32)xp;
	e->vx = (entity_random() * 0.2f - 0.1f) * 2.0f;
	e->vy = entity_random() * 0.2f * 2.0f;
	e->vz = (entity_random() * 0.2f - 0.1f) * 2.0f;
}

/* Drops everything the player carries at the feet: inventory, held stack and experience. Used on death. */
void drop_all_items(void)
{
	if (container_kind) container_close();
	int i;
	for (i = 0; i < INVENTORY_SLOTS; ++i) {
		spill_stack(&inventory[i]);
		memset(&inventory[i], 0, sizeof inventory[i]);
		inventory[i].count = 0;
	}
	for (i = 0; i < 4; ++i) {
		spill_stack(&armor[i]);
		memset(&armor[i], 0, sizeof armor[i]);
	}
	spill_stack(&held_stack);
	memset(&held_stack, 0, sizeof held_stack);
	held_stack.count = 0;
	/* EntityPlayer.getExperiencePoints: seven a level and no more than 100 are left behind */
	{
		int left = level_of(experience) * 7;
		if (left > 100) left = 100;
		if (left) spawn_entity_xp(player_x, player_y - PLAYER_EYE_HEIGHT, player_z, left);
	}
	experience = 0;
}

void open_inventory(void)
{
	achievement_unlock(ACH_OPEN_INVENTORY);
	if (spectator_mode) return; /* no creative menu or inventory for a spectator */
	container_open(survival_active ? UI_INVENTORY : UI_CREATIVE, NULL);
}

void close_inventory(void)
{
	const int creative = container_kind == UI_CREATIVE;
	if (container_kind) container_close();
	if (held_stack.count && !creative) { /* the creative screen's cursor stack is gone with it */
		int left = inventory_give_stack(&held_stack);
		if (left > 0) {
			held_stack.count = (u8)left;
			drop_stack(&held_stack);
		}
	}
	memset(&held_stack, 0, sizeof held_stack);
	inventory_open = 0;
}

/* Tool class that works a block (TOOL_NONE when none speeds it) and the harvest level it needs, from the 1.7.10 tool block sets and materials. Blocks marked BF_TOOL need that tool to drop anything. */
static int block_tool(int block, int *level)
{
	*level = 0;
	switch (block) {
	case BLOCK_OBSIDIAN: *level = 3; return TOOL_PICKAXE;
	case BLOCK_DIAMOND_ORE: case BLOCK_DIAMOND_BLOCK: case BLOCK_GOLD_ORE: case BLOCK_GOLD_BLOCK:
	case BLOCK_EMERALD_ORE: case BLOCK_EMERALD_BLOCK: case BLOCK_REDSTONE_ORE: case BLOCK_REDSTONE_ORE_LIT: *level = 2; return TOOL_PICKAXE;
	case BLOCK_IRON_ORE: case BLOCK_IRON_BLOCK: case BLOCK_LAPIS_ORE: case BLOCK_LAPIS_BLOCK: *level = 1; return TOOL_PICKAXE;
	case BLOCK_ICE: return TOOL_PICKAXE;
	case BLOCK_CRAFTING_TABLE: case BLOCK_CHEST: case BLOCK_TRAPPED_CHEST: case BLOCK_WOOD_PLATE: case BLOCK_DAYLIGHT_SENSOR: return TOOL_AXE;
	case BLOCK_FARMLAND: return TOOL_SHOVEL;
	case BLOCK_GRASS: case BLOCK_SNOWY_GRASS: case BLOCK_DIRT: case BLOCK_SAND: case BLOCK_RED_SAND: case BLOCK_GRAVEL: case BLOCK_CLAY:
	case BLOCK_PODZOL: case BLOCK_MYCELIUM: case BLOCK_SOUL_SAND: case BLOCK_SNOW: case BLOCK_SNOW_LAYER: return TOOL_SHOVEL;
	case BLOCK_LOG: case BLOCK_NOTEBLOCK: case BLOCK_BOOKSHELF: case BLOCK_JUKEBOX: case BLOCK_PUMPKIN: case BLOCK_OAK_FENCE:
	case BLOCK_BROWN_MUSHROOM_BLOCK: case BLOCK_RED_MUSHROOM_BLOCK: case BLOCK_MUSHROOM_STEM: return TOOL_AXE;
	case BLOCK_COBWEB: return TOOL_SWORD;
	case BLOCK_DISPENSER: case BLOCK_DROPPER: case BLOCK_HOPPER: case BLOCK_RAIL: case BLOCK_POWERED_RAIL: case BLOCK_DETECTOR_RAIL: case BLOCK_ACTIVATOR_RAIL: return TOOL_PICKAXE;
	case BLOCK_JACK_O_LANTERN: case BLOCK_COCOA: case BLOCK_NETHER_BRICK_FENCE: return block == BLOCK_NETHER_BRICK_FENCE ? TOOL_PICKAXE : TOOL_AXE;
	default: break;
	}
	if (block >= BLOCK_SPRUCE_STAIRS && block <= BLOCK_DARK_OAK_STAIRS_SOUTH_TOP) return TOOL_AXE;
	if ((block >= BLOCK_BIRCH_LOG && block <= BLOCK_DARK_OAK_LOG) || (block >= BLOCK_OAK_PLANKS && block <= BLOCK_DARK_OAK_PLANKS) ||
		(block >= BLOCK_OAK_SLAB && block <= BLOCK_DARK_OAK_SLAB_TOP) || (block >= BLOCK_OAK_STAIRS && block <= BLOCK_OAK_STAIRS_SOUTH_TOP) ||
		block == BLOCK_OAK_DOOR || block == BLOCK_TRAPDOOR || block == BLOCK_FENCE_GATE || block == BLOCK_SIGN_STANDING || block == BLOCK_SIGN_WALL) return TOOL_AXE;
	return (block_def(block)->flags & BF_TOOL) ? TOOL_PICKAXE : TOOL_NONE;
}

/* Mining speed of an item on a block: the tool's efficiency when it is the right class, shears and swords on what they cut, else 1. */
static f32 tool_speed(const ItemDef *def, int block, int tool)
{
	int leaves = block == BLOCK_LEAVES || (block >= BLOCK_BIRCH_LEAVES && block <= BLOCK_DARK_OAK_LEAVES);
	if (block == BLOCK_COBWEB && (def->tool == TOOL_SWORD || def->tool == TOOL_SHEARS)) return 15.0f;
	if (def->tool == TOOL_SHEARS) return leaves ? 15.0f : (block >= BLOCK_WHITE_WOOL && block <= BLOCK_BLACK_WOOL) ? 5.0f : 1.0f;
	if (def->tool == TOOL_SWORD) return (leaves || block == BLOCK_PUMPKIN || block == BLOCK_JACK_O_LANTERN || block == BLOCK_COCOA || block == BLOCK_MELON || is_cross(block) || (block >= BLOCK_VINE && block <= BLOCK_VINE_SOUTH)) ? 1.5f : 1.0f;
	if (def->tool && def->tool == tool) return (f32)def->speed;
	if (def->tool == TOOL_AXE && block != BLOCK_COBWEB && (is_cross(block) || (block >= BLOCK_VINE && block <= BLOCK_VINE_SOUTH))) return (f32)def->speed;
	return 1.0f;
}

/* Whether the held item lets a block drop what it should: blocks that need no tool always do, the others need the right class at a high enough level. */
static int can_harvest(int block)
{
	int level, tool = block_tool(block, &level);
	const ItemDef *def = item_def(hand_item());
	if (!(block_def(block)->flags & BF_TOOL)) return 1;
	if (block == BLOCK_COBWEB) return def->tool == TOOL_SWORD || def->tool == TOOL_SHEARS;
	return def->tool && def->tool == tool && def->tier >= level;
}

/* Seconds to break a block with the held item: 1.5 s per hardness point with bare hands or when the tool may harvest it, 5 s when it may not, divided by the tool's speed. Instant blocks return 0. */
f32 block_break_seconds(int block)
{
	f32 hardness = block_hardness(block);
	int level, tool = block_tool(block, &level);
	/* BlockSilverfish: softer than the stone it passes for, which is how it shows, and any hand takes it */
	if (hardness <= 0.0f) return 0.0f;
	{
		f32 speed = tool_speed(item_def(hand_item()), block, tool);
		int efficiency = held_ench(EN_EFFICIENCY);
		if (efficiency && speed > 1.0f) speed += (f32)(efficiency * efficiency + 1);
		/* EntityPlayer.getBreakSpeed: a head under water slows mining five times without Aqua Affinity */
		if (player_air < PLAYER_AIR_MAX && !armor_ench(EN_AQUA_AFFINITY)) speed /= 5.0f;
		return hardness * (can_harvest(block) ? HARDNESS_HAND_FACTOR : HARDNESS_TOOL_FACTOR) / (speed * effect_dig_scale());
	}
}

/* Items a broken block leaves, from the 1.7.10 drop tables (no Fortune): returns the item and sets count. Nothing when the tool may not harvest it. */
/* Block.canSilkHarvest: the blocks Silk Touch takes whole. */
static int silkable(int block)
{
	switch (block) {
	case BLOCK_STONE: case BLOCK_GRASS: case BLOCK_SNOWY_GRASS: case BLOCK_MYCELIUM: case BLOCK_PODZOL: case BLOCK_GLASS: case BLOCK_GLASS_PANE:
	case BLOCK_COAL_ORE: case BLOCK_DIAMOND_ORE: case BLOCK_LAPIS_ORE: case BLOCK_REDSTONE_ORE: case BLOCK_REDSTONE_ORE_LIT: case BLOCK_EMERALD_ORE: case BLOCK_QUARTZ_ORE:
	case BLOCK_ICE: case BLOCK_PACKED_ICE: case BLOCK_GLOWSTONE: case BLOCK_CLAY: case BLOCK_SNOW: case BLOCK_GRAVEL: case BLOCK_BOOKSHELF: case BLOCK_MELON:
	case BLOCK_BROWN_MUSHROOM_BLOCK: case BLOCK_RED_MUSHROOM_BLOCK: case BLOCK_MUSHROOM_STEM: case BLOCK_LEAVES: case BLOCK_COBWEB:
		return 1;
	default:
		return (block >= BLOCK_BIRCH_LEAVES && block <= BLOCK_DARK_OAK_LEAVES) || block == BLOCK_ENDER_CHEST || (block >= BLOCK_WHITE_STAINED_GLASS && block <= BLOCK_BLACK_STAINED_PANE);
	}
}

static int plain_drop(int block, int *count);

/* The drop with Silk Touch and Fortune applied, after BlockOre, BlockRedstoneOre, BlockGlowstone, BlockMelon and BlockGravel. */
static int block_drop(int block, int *count)
{
	int fortune = held_ench(EN_FORTUNE), drop;
	*count = 1;
	if (held_ench(EN_SILK_TOUCH) && silkable(block) && can_harvest(block)) return block == BLOCK_SNOWY_GRASS ? BLOCK_GRASS : block == BLOCK_REDSTONE_ORE_LIT ? BLOCK_REDSTONE_ORE : block;
	drop = plain_drop(block, count);
	if (!fortune || drop == BLOCK_AIR) return drop;
	switch (block) {
	case BLOCK_COAL_ORE: case BLOCK_DIAMOND_ORE: case BLOCK_EMERALD_ORE: case BLOCK_QUARTZ_ORE: case BLOCK_LAPIS_ORE: {
		int extra = (int)(entity_random() * (f32)(fortune + 2)) - 1;
		if (extra > 0) *count *= extra + 1;
		break;
	}
	case BLOCK_REDSTONE_ORE: case BLOCK_REDSTONE_ORE_LIT: *count += (int)(entity_random() * (f32)(fortune + 1)); break;
	case BLOCK_GLOWSTONE: *count += (int)(entity_random() * (f32)(fortune + 1)); if (*count > 4) *count = 4; break;
	case BLOCK_MELON: *count += (int)(entity_random() * (f32)(fortune + 1)); if (*count > 9) *count = 9; break;
	case BLOCK_GRAVEL: if (fortune >= 3 || entity_random() < 1.0f / (f32)(10 - fortune * 3)) return ITEM_FLINT; break;
	default: break;
	}
	return drop;
}

static int plain_drop(int block, int *count)
{
	*count = 1;
	if (!can_harvest(block)) return BLOCK_AIR;
	if (item_def(hand_item())->tool == TOOL_SHEARS) {
		/* shears keep leaves, grass, ferns, dead bushes and vines whole; the tall ones come away as two of the short */
		if (is_leaf_block(block) || block == BLOCK_TALL_GRASS || block == BLOCK_FERN || block == BLOCK_DEAD_BUSH) return block;
		if (is_vine(block)) return BLOCK_VINE;
		if (block == BLOCK_DOUBLE_TALLGRASS || block == BLOCK_DOUBLE_TALLGRASS_TOP) { *count = 2; return BLOCK_TALL_GRASS; }
		if (block == BLOCK_LARGE_FERN || block == BLOCK_LARGE_FERN_TOP) { *count = 2; return BLOCK_FERN; }
	}
	return block_natural_drop(block, count);
}

/* The 1.7.10 drop with no tool in question, as an explosion or decay leaves it. */
int block_natural_drop(int block, int *count)
{
	const BlockDef *def = block_def(block);
	f32 r = entity_random();
	*count = 1;
	switch (block) {
	case BLOCK_STONE: return BLOCK_COBBLESTONE;
	case BLOCK_OAK_DOOR: return ITEM_WOODEN_DOOR;
	case BLOCK_IRON_DOOR: return ITEM_IRON_DOOR;
	case BLOCK_SIGN_STANDING: case BLOCK_SIGN_WALL: return ITEM_SIGN;
	case BLOCK_GRASS: case BLOCK_SNOWY_GRASS: case BLOCK_MYCELIUM: case BLOCK_PODZOL: return BLOCK_DIRT;
	case BLOCK_COAL_ORE: return ITEM_COAL;
	case BLOCK_DIAMOND_ORE: return ITEM_DIAMOND;
	case BLOCK_EMERALD_ORE: return ITEM_EMERALD;
	case BLOCK_QUARTZ_ORE: return ITEM_QUARTZ;
	case BLOCK_LAPIS_ORE: *count = 4 + (int)(r * 5.0f); return ITEM_DYE_BLUE;
	case BLOCK_REDSTONE_ORE: case BLOCK_REDSTONE_ORE_LIT: *count = 4 + (int)(r * 2.0f); return ITEM_REDSTONE;
	case BLOCK_GLOWSTONE: *count = 2 + (int)(r * 3.0f); return ITEM_GLOWSTONE_DUST;
	case BLOCK_CLAY: *count = 4; return ITEM_CLAY_BALL;
	case BLOCK_DOUBLE_STONE_SLAB: *count = 2; return BLOCK_STONE_SLAB;
	case BLOCK_SNOW: *count = 4; return ITEM_SNOWBALL;
	case BLOCK_SNOW_LAYER: return ITEM_SNOWBALL;
	case BLOCK_BOOKSHELF: *count = 3; return ITEM_BOOK;
	case BLOCK_MELON: *count = 3 + (int)(r * 5.0f); return ITEM_MELON_SLICE;
	case BLOCK_BED: return ITEM_BED;
	case BLOCK_GRAVEL: return r < 0.1f ? ITEM_FLINT : BLOCK_GRAVEL;
	case BLOCK_TALL_GRASS: case BLOCK_FERN: return r < 0.125f ? ITEM_WHEAT_SEEDS : BLOCK_AIR;
	case BLOCK_DEAD_BUSH: return BLOCK_AIR; /* sticks came after 1.7.10 */
	case BLOCK_ICE: case BLOCK_PACKED_ICE: case BLOCK_MOB_SPAWNER: return BLOCK_AIR;
	/* oak and dark oak leaves also give an apple one time in two hundred */
	case BLOCK_LEAVES: return r < 0.05f ? BLOCK_OAK_SAPLING : r < 0.055f ? ITEM_APPLE : BLOCK_AIR;
	case BLOCK_SPRUCE_LEAVES: return r < 0.05f ? BLOCK_SPRUCE_SAPLING : BLOCK_AIR;
	case BLOCK_BIRCH_LEAVES: return r < 0.05f ? BLOCK_BIRCH_SAPLING : BLOCK_AIR;
	case BLOCK_JUNGLE_LEAVES: return r < 0.025f ? BLOCK_JUNGLE_SAPLING : BLOCK_AIR;
	case BLOCK_DARK_OAK_LEAVES: return r < 0.05f ? BLOCK_DARK_OAK_SAPLING : r < 0.055f ? ITEM_APPLE : BLOCK_AIR;
	case BLOCK_ACACIA_LEAVES: return r < 0.05f ? BLOCK_ACACIA_SAPLING : BLOCK_AIR;
	case BLOCK_CAULDRON: return ITEM_CAULDRON;
	case BLOCK_REDSTONE_WIRE: case BLOCK_REPEATER_OFF: case BLOCK_REPEATER_ON: case BLOCK_COMPARATOR_OFF: case BLOCK_COMPARATOR_ON: case BLOCK_TRIPWIRE: return redstone_item(block);
	case BLOCK_FLOWER_POT: return ITEM_FLOWER_POT;
	case BLOCK_ENDER_CHEST: *count = 8; return BLOCK_OBSIDIAN;
	case BLOCK_COBWEB: return ITEM_STRING;
	case BLOCK_DOUBLE_TALLGRASS: case BLOCK_DOUBLE_TALLGRASS_TOP: case BLOCK_LARGE_FERN: case BLOCK_LARGE_FERN_TOP: return BLOCK_AIR;
	/* BlockHugeMushroom.quantityDropped: a roll of ten less seven. The stem belongs to either cap, and does not say which. */
	case BLOCK_BROWN_MUSHROOM_BLOCK: case BLOCK_RED_MUSHROOM_BLOCK: case BLOCK_MUSHROOM_STEM:
		*count = (int)(r * 10.0f) - 7;
		if (*count <= 0) return BLOCK_AIR;
		return block == BLOCK_RED_MUSHROOM_BLOCK || (block == BLOCK_MUSHROOM_STEM && entity_random() < 0.5f) ? BLOCK_RED_MUSHROOM : BLOCK_BROWN_MUSHROOM;
	case BLOCK_VINE: case BLOCK_VINE_WEST: case BLOCK_VINE_EAST: case BLOCK_VINE_NORTH: case BLOCK_VINE_SOUTH: return BLOCK_AIR;
	default: return (def->flags & BF_NO_DROP) ? BLOCK_AIR : def->drop ? def->drop : block;
	}
}

/* EntityLivingBase.renderBrokenItemStack: the sound of a tool that wore out, and its crumbs. */
static void tool_broke(int item)
{
	sound_play_item_break();
	spawn_tool_crumbs(item, player_x, player_y, player_z, yaw, pitch);
}

/* Wears a stack by amount uses, as ItemStack.damageItem: tools and armour keep a wear byte (see ItemStack), and the stack goes when it passes the item's durability. Returns 1 when it broke. */
static int stack_damage(ItemStack *stack, int amount)
{
	int max = item_def(stack->item)->durability, i, cap;
	if (!stack->count || !max) return 0;
	cap = max < 255 ? max : 255;
	for (i = 0; i < amount; ++i) {
		if (ench_saves_use(stack)) continue;
		if (max <= 255 || entity_random() * (f32)max < 255.0f) ++stack->wear;
	}
	if (max <= 255 ? stack->wear > cap : stack->wear >= cap) {
		stat_item(stack->item, BY_BROKEN, 1);
		tool_broke(stack->item);
		memset(stack, 0, sizeof *stack);
		return 1;
	}
	return 0;
}

/* Wears the held stack. Creative does not wear. */
void hand_item_damage(int amount)
{
	if (!survival_active) return;
	if (stack_damage(&inventory[hotbar_selection], amount)) selected_block = hand_block();
}

void armor_damage(int piece, int amount)
{
	if (survival_active) stack_damage(&armor[piece], amount);
}

/* Sum of the defence points of the worn armour. */
int armor_points(void)
{
	int i, total = 0;
	for (i = 0; i < 4; ++i)
		if (armor[i].count) total += item_def(armor[i].item)->armor;
	return total;
}

/* EntityLivingBase.applyArmorCalculations: damage is scaled by (25 - armour) / 25, and each worn piece wears by a quarter of the blow, at least 1. */
f32 armor_absorb(f32 damage)
{
	int points = armor_points(), i, wear;
	if (points <= 0) return damage;
	wear = (int)(damage / 4.0f);
	if (wear < 1) wear = 1;
	for (i = 0; i < 4; ++i) stack_damage(&armor[i], wear);
	return damage * (f32)(25 - points) / 25.0f;
}

/* A random integer from lo to hi, both included. */
int random_between(int lo, int hi)
{
	return lo + (int)(entity_random() * (f32)(hi - lo + 1));
}

/* Experience in hundredths of a point as whole points: the rest is the chance of one more, as the furnace rolls it. */
int xp_round(int hundredths)
{
	int n = hundredths / 100;
	if ((int)(entity_random() * 100.0f) < hundredths % 100) ++n;
	return n;
}

/* Experience a block pays when broken with the right tool: Block.quantityDroppedWithBonus' dropXpOnBlockBreak ranges of 1.7.10. */
static int block_xp(int block)
{
	switch (block) {
	case BLOCK_COAL_ORE: return random_between(0, 2);
	case BLOCK_DIAMOND_ORE: case BLOCK_EMERALD_ORE: return random_between(3, 7);
	case BLOCK_LAPIS_ORE: case BLOCK_QUARTZ_ORE: return random_between(2, 5);
	case BLOCK_REDSTONE_ORE: case BLOCK_REDSTONE_ORE_LIT: return random_between(1, 5);
	case BLOCK_MOB_SPAWNER: return 15 + random_between(0, 14) + random_between(0, 14);
	default: return 0;
	}
}

/* Breaks the targeted block. Survival drops its item and experience, costs a little food and wears the tool. */
void break_target_block(void)
{
	int block = block_at(target_x, target_y, target_z);
	int drop, count = 1, egg = block >= BLOCK_STONE_MONSTER_EGG && block <= BLOCK_CHISELED_STONE_BRICK_MONSTER_EGG;
	/* what is left of a cut cane or cactus starts growing again, also one the world made */
	if ((block == BLOCK_SUGAR_CANE || block == BLOCK_CACTUS) && block_at(target_x, target_y - 1, target_z) == block) farm_register(target_x, target_y - 1, target_z);
	if (survival_active && farm_is_crop(block)) {
		farm_harvest(block, target_x, target_y, target_z);
		drop = BLOCK_AIR;
	} else if (survival_active) {
		drop = block_drop(block, &count);
	} else {
		drop = BLOCK_AIR;
	}
	/* a damaged anvil stays damaged as an item */
	if ((block == BLOCK_ANVIL || block == BLOCK_ANVIL_X) && drop == BLOCK_ANVIL && bdata_get(target_x, target_y, target_z)) {
		ItemStack worn = { 0 };
		worn.item = BLOCK_ANVIL;
		worn.count = 1;
		worn.wear = bdata_get(target_x, target_y, target_z);
		spawn_entity_flung(target_x + 0.5f, target_y + 0.3f, target_z + 0.5f, &worn, 0.0f, 0.15f, 0.0f);
		drop = BLOCK_AIR;
	}
	/* BlockSilverfish.createStackedBlock: Silk Touch brings away the host block, and the silverfish comes out all the same */
	if (egg && survival_active && held_ench(EN_SILK_TOUCH)) {
		static const BlockId host[6] = { BLOCK_STONE, BLOCK_COBBLESTONE, BLOCK_STONEBRICK, BLOCK_MOSSY_STONEBRICK, BLOCK_CRACKED_STONEBRICK, BLOCK_CARVED_STONEBRICK };
		drop = host[block - BLOCK_STONE_MONSTER_EGG];
		count = 1;
	}
	set_block(target_x, target_y, target_z, BLOCK_AIR);
	/* BlockIce.harvestBlock: broken over something, it leaves its water */
	if (block == BLOCK_ICE && !in_nether() && survival_active && !held_ench(EN_SILK_TOUCH)) {
		int below = block_at(target_x, target_y - 1, target_z);
		if (is_fluid(below) || is_collidable(below)) set_block(target_x, target_y, target_z, (BlockId)fluid_source(FLUID_WATER));
	}
	if (egg) {
		/* one from being broken; broken by hand without Silk Touch, the drop lets out a second */
		mobs_hatch_egg(target_x, target_y, target_z);
		if (survival_active && !held_ench(EN_SILK_TOUCH)) mobs_hatch_egg(target_x, target_y, target_z);
	}
	stat_item(block, BY_MINED, 1);
	spawn_break_particles(block, target_x, target_y, target_z);
	sound_play_break(block);
	if (survival_active) {
		/* Block.dropBlockAsItem: somewhere in the middle 0.7 of the cell */
		if (drop != BLOCK_AIR && count > 0) spawn_entity_item(target_x + 0.15f + entity_random() * 0.7f, target_y + 0.15f + entity_random() * 0.7f, target_z + 0.15f + entity_random() * 0.7f, drop, count);
		if (can_harvest(block) && !(held_ench(EN_SILK_TOUCH) && silkable(block))) spawn_entity_xp(target_x + 0.5f, target_y + 0.5f, target_z + 0.5f, block_xp(block));
		exhaustion += EXHAUSTION_PER_BREAK;
		int tool = item_def(hand_item())->tool;
		if (tool == TOOL_SHEARS) {
			/* ItemShears.onBlockDestroyed: only what they cut wears them, however soft */
			if (is_leaf_block(block) || block == BLOCK_COBWEB || block == BLOCK_TALL_GRASS || block == BLOCK_FERN || is_vine(block) || block == BLOCK_TRIPWIRE) hand_item_damage(1);
		} else if (block_hardness(block) > 0.0f) {
			/* ItemTool.onBlockDestroyed costs 1, ItemSword 2; other items do not wear on blocks */
			if (tool == TOOL_SWORD) hand_item_damage(2);
			else if (tool == TOOL_PICKAXE || tool == TOOL_AXE || tool == TOOL_SHOVEL) hand_item_damage(1);
		}
	}
	target_valid = 0;
}

/* Whether the inventory can take at least one of the block. */
static int inventory_has_room(int item)
{
	int i, stack_max = item_stack_max(item);
	if (stack_max <= 0) return 0;
	for (i = 0; i < INVENTORY_SLOTS; ++i) {
		if (inventory[i].count == 0) return 1;
		if (inventory[i].item == item && inventory[i].count < stack_max) return 1;
	}
	return 0;
}

/* Joins close entities of the same kind (and item for stacks) into the first one, however big it grows; resting ones drift toward it. Orbs add their value, stacks their count. */
static void merge_entities(f32 dt)
{
	int i, j;
	for (i = 0; i < ENTITY_MAX; ++i) {
		Entity *a = &entities[i];
		const EntityDef *def;
		if (!a->active) continue;
		def = entity_def(a->kind);
		for (j = i + 1; j < ENTITY_MAX; ++j) {
			Entity *b = &entities[j];
			f32 dx, dy, dz, dist, step;
			if (!b->active || b->kind != a->kind) continue;
			if (def->merge_same_block && (b->item != a->item || b->wear != a->wear || b->repair != a->repair || b->name != a->name || b->tag != a->tag || memcmp(b->ench, a->ench, sizeof a->ench))) continue;
			dx = a->x - b->x;
			dy = a->y - b->y;
			dz = a->z - b->z;
			/* either side alone past the range puts the distance past it */
			if (fabsf(dy) > ENTITY_MERGE_HEIGHT || fabsf(dx) > ENTITY_CLUMP_RANGE || fabsf(dz) > ENTITY_CLUMP_RANGE) continue;
			dist = sqrtf(dx * dx + dz * dz);
			if (dist > ENTITY_CLUMP_RANGE) continue;
			if (dist > ENTITY_MERGE_RANGE) {
				step = ENTITY_CLUMP_SPEED * dt;
				if (step > dist - ENTITY_MERGE_RANGE) step = dist - ENTITY_MERGE_RANGE;
				if (b->ground && !solid_at(floor_to_int(b->x + dx / dist * step), floor_to_int(b->y), floor_to_int(b->z + dz / dist * step))) {
					b->x += dx / dist * step;
					b->z += dz / dist * step;
				}
				continue;
			}
			if (def->carry == CARRY_XP) {
				a->xp += b->xp;
			} else {
				a->count += b->count;
			}
			if (b->age < a->age) a->age = b->age; /* a stack lives as long as its newest member */
			b->active = 0;
		}
	}
}

/* Whether the player can take the entity now: XP always, a stack when the inventory has room for its block. */
static f32 orb_wait; /* xpCooldown: one orb every two ticks */
static int can_collect(const Entity *e)
{
	if (survival_active && health <= 0.0f) return 0; /* the dead pick nothing up */
	switch (entity_def(e->kind)->carry) {
	case CARRY_XP: return orb_wait <= 0.0f;
	case CARRY_ITEM: return inventory_has_room(e->item);
	default: return 0;
	}
}

/* Puts an entity into the player: experience, or a stack as far as the inventory has room. */
static void collect_entity(Entity *e)
{
	int left, give;
	if (entity_def(e->kind)->carry == CARRY_XP) {
		add_experience(e->xp);
		e->active = 0;
		sound_play_orb();
		orb_wait = 2.0f;
		return;
	}
	give = e->count > 100000u ? 100000 : (int)e->count;
	{
		ItemStack proto = { 0 };
		proto.item = e->item;
		proto.wear = e->wear;
		proto.repair = e->repair;
		proto.name = e->name;
		proto.tag = e->tag;
		memcpy(proto.ench, e->ench, sizeof proto.ench);
		left = inventory_add_stack(&proto, give);
	}
	e->count = e->count - (u32)give + (u32)left;
	if (left < give) {
		achievement_picked_up(e->item);
		sound_play_pop();
	}
	if (e->count == 0) e->active = 0;
}

/* True when a box of the given half width and height with its underside at (x, y, z) overlaps a solid block. */
static int entity_blocked(f32 x, f32 y, f32 z, f32 hw, f32 h)
{
	const f32 eps = 0.0001f;
	int bx, by, bz;
	int x0 = floor_to_int(x - hw), x1 = floor_to_int(x + hw - eps);
	int y0 = floor_to_int(y), y1 = floor_to_int(y + h - eps);
	int z0 = floor_to_int(z - hw), z1 = floor_to_int(z + hw - eps);
	for (bx = x0; bx <= x1; ++bx)
		for (by = y0; by <= y1; ++by)
			for (bz = z0; bz <= z1; ++bz)
				if (solid_at(bx, by, bz) || block_model_hits(bx, by, bz, x, y, z, hw, h)) return 1;
	return 0;
}

/* Share of its speed an entity keeps over one step. powf is slow, and every entity takes steps of the same length. */
static struct { f32 dt, ice, ground, air; } entity_drag;

static void set_entity_drag(f32 dt)
{
	if (entity_drag.dt == dt && entity_drag.air != 0.0f) return;
	entity_drag.dt = dt;
	entity_drag.ice = powf(0.9604f, dt);
	entity_drag.ground = powf(0.588f, dt);
	entity_drag.air = powf(0.98f, dt);
}

/* A cactus destroys a dropped item that touches it; its box stops a pixel short of the cell, so touching is standing against it. */
static int entity_on_cactus(const Entity *e, f32 hw, f32 h)
{
	f32 reach = hw + 0.02f - 0.0625f;
	int x, y, z;
	for (x = floor_to_int(e->x - reach); x <= floor_to_int(e->x + reach); ++x)
		for (y = floor_to_int(e->y - 0.02f); y <= floor_to_int(e->y + h); ++y)
			for (z = floor_to_int(e->z - reach); z <= floor_to_int(e->z + reach); ++z)
				if (block_at(x, y, z) == BLOCK_CACTUS) return 1;
	return 0;
}

/* One tick of EntityItem.onUpdate or EntityXPOrb.onUpdate, dt ticks long: gravity, a pull toward the player for orbs, movement against solid blocks, then drag. Lava throws the entity up and burns it. */
static void step_entity(Entity *e, f32 dt, f32 target_y)
{
	const int is_xp = entity_def(e->kind)->carry == CARRY_XP;
	const f32 hw = is_xp ? 0.25f : 0.125f, h = is_xp ? 0.5f : 0.25f;
	f32 nx, ny, nz, f;
	int bx = floor_to_int(e->x), by = floor_to_int(e->y + 0.1f), bz = floor_to_int(e->z), here;
	here = block_at(bx, by, bz);
	if (is_fluid(here) && fluid_kind(here) == FLUID_LAVA) {
		spawn_smoke(e->x, e->y + 0.1f, e->z, 0.0f, 0.0f, 0.0f, 1.0f);
		sound_play_burnt_at(e->x, e->y, e->z);
		e->active = 0; /* burnt up: lava hits an item for 4 of its 5 health every tick */
		return;
	}
	if (here == BLOCK_FIRE) {
		spawn_smoke(e->x, e->y + 0.1f, e->z, 0.0f, 0.0f, 0.0f, 1.0f);
		sound_play_burnt_at(e->x, e->y, e->z);
		e->active = 0; /* fire deals 1 a tick to a 5 health item: gone in a quarter second, which is not worth a burning state here */
		return;
	}
	if (!is_xp && entity_on_cactus(e, hw, h)) {
		e->active = 0;
		return;
	}
	if (entity_blocked(e->x, e->y, e->z, hw, h)) e->y += 0.1f * dt; /* EntityXPOrb and EntityItem push themselves out of a block they are inside */
	e->vy -= (is_xp ? 0.03f : 0.04f) * dt;
	if (is_fluid(here) && fluid_kind(here) == FLUID_WATER) {
		if (!e->wet && e->vy < -0.1f) sound_play_wet_at(1, sqrtf(e->vy * e->vy + 0.2f * (e->vx * e->vx + e->vz * e->vz)), e->x, e->y, e->z);
		e->wet = 1;
		/* EntityItem.handleWaterMovement: it sinks as through air, and a current carries it */
		f32 run[3];
		if (water_current(bx, by, bz, run)) {
			e->vx += run[0] * WATER_PUSH * dt;
			e->vy += run[1] * WATER_PUSH * dt;
			e->vz += run[2] * WATER_PUSH * dt;
		}
	}
	if (is_xp && !spectator_mode) {
		/* EntityXPOrb: a pull toward the player within eight blocks, strongest when close */
		f32 dx = (player_x - e->x) / 8.0f, dy = (target_y - (e->y + 0.25f)) / 8.0f, dz = (player_z - e->z) / 8.0f;
		f32 d = sqrtf(dx * dx + dy * dy + dz * dz), k = 1.0f - d;
		if (k > 0.0f && d > 0.0001f) {
			k *= k;
			e->vx += dx / d * k * 0.1f * dt;
			e->vy += dy / d * k * 0.1f * dt;
			e->vz += dz / d * k * 0.1f * dt;
		}
	}
	nx = e->x + e->vx * dt;
	nz = e->z + e->vz * dt;
	ny = e->y + e->vy * dt;
	if (entity_blocked(nx, e->y, e->z, hw, h)) {
		nx = e->x;
		e->vx = 0.0f;
	}
	if (entity_blocked(nx, e->y, nz, hw, h)) {
		nz = e->z;
		e->vz = 0.0f;
	}
	e->ground = 0;
	if (entity_blocked(nx, ny, nz, hw, h)) {
		if (e->vy < 0.0f) {
			{
				f32 top = body_surface_below(nx, e->y, nz, hw);
				ny = top >= 0.0f && top <= e->y + 0.01f ? top : floorf(ny) + 1.0f; /* a slab or stair holds an item at its real top */
			}
			e->ground = 1;
			while (entity_blocked(nx, ny, nz, hw, h) && ny < e->y + 1.0f) ny += 1.0f; /* buried: climb out */
		} else {
			ny = e->y;
		}
		e->vy = 0.0f;
	}
	e->x = nx;
	e->y = ny;
	e->z = nz;
	/* EntityItem keeps 0.98 in the air and 0.6 * 0.98 on the ground; the same for an orb (0.6 * 0.98) */
	f = e->ground ? entity_drag.ground : entity_drag.air;
	if (e->ground && (e->vx != 0.0f || e->vz != 0.0f)) {
		int under = block_at(floor_to_int(nx), floor_to_int(ny - 0.1f), floor_to_int(nz));
		if (under == BLOCK_ICE || under == BLOCK_PACKED_ICE) f = entity_drag.ice; /* it slides */
	}
	e->vx *= f;
	e->vz *= f;
	e->vy *= entity_drag.air;
}

/* Merging, movement, pickup and despawn for every active entity. ticks is the simulation ticks this frame. */
void update_entities(f32 ticks)
{
	f32 dt = ticks / 20.0f;
	f32 feet = player_y - PLAYER_EYE_HEIGHT;
	int i, steps = (int)ceilf(ticks);
	static f32 merge_timer;
	if (steps < 1) steps = 1;
	if (steps > 4) steps = 4;
	set_entity_drag(ticks / (f32)steps);
	merge_timer += ticks;
	if (orb_wait > 0.0f) orb_wait -= ticks;
	if (merge_timer >= 3.0f) {
		merge_entities(merge_timer / 20.0f);
		merge_timer = 0.0f;
	}
	for (i = 0; i < ENTITY_MAX; ++i) {
		Entity *e = &entities[i];
		const EntityDef *def;
		f32 reach_x, h;
		int s;
		if (!e->active) continue;
		def = entity_def(e->kind);
		e->age += dt;
		if (e->age >= ENTITY_LIFETIME || e->y < 0.0f) {
			e->active = 0;
			continue;
		}
		for (s = 0; s < steps && e->active; ++s) step_entity(e, ticks / (f32)steps, player_y + 0.12f); /* EntityXPOrb aims at posY + getEyeHeight, which is 0.12 for a player whose posY is the eye */
		if (!e->active) continue;
		/* EntityPlayer collects whatever touches its box grown 1 sideways and 0.5 up and down */
		reach_x = 0.3f + 1.0f + (def->carry == CARRY_XP ? 0.25f : 0.125f);
		h = def->carry == CARRY_XP ? 0.5f : 0.25f;
		if (!spectator_mode && !(survival_active && health <= 0.0f) && e->age >= (def->carry == CARRY_XP ? ENTITY_XP_DELAY : ENTITY_PICKUP_DELAY) && fabsf(player_x - e->x) < reach_x && fabsf(player_z - e->z) < reach_x &&
			e->y + h > feet - 0.5f && e->y < feet + PLAYER_HEIGHT + 0.5f && can_collect(e))
			collect_entity(e);
	}
}
