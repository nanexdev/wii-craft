#include "beacon.h"
#include "structures.h"
#include "books.h"
#include "progress.h"
#include "trade.h"
#include "relics.h"
#include "redstone.h"
#include "rails.h"
#include "carts.h"
#include "blockticks.h"
#include "weather.h"
#include "arrows.h"
#include "boats.h"
#include "spawn.h"
#include "fishing.h"
#include "projectiles.h"
#include "gameplay.h"
#include "brewing.h"
#include "enchant.h"
#include "decor.h"
#include "devices.h"
#include "ambience.h"
#include "effects.h"
#include "blockdata.h"
#include "container.h"
#include "farming.h"
#include "blast.h"
#include "blocks.h"
#include "chunks.h"
#include "hand.h"
#include "gui.h"
#include "lighting.h"
#include "items.h"
#include "menu.h"
#include "mesh.h"
#include "mobs.h"
#include "particles.h"
#include "sound.h"
#include "state.h"
#include "survival.h"
#include "world.h"
#include "world_edit.h"

int solid_at(int x, int y, int z);

/* Solids, models, wall sprites, plants, plates and partial blocks can be targeted. Fluids cannot, so the ray passes them. */
static int targetable_at(int x, int y, int z)
{
	int block = block_at(x, y, z);
	if (block == BLOCK_FIRE) return 0; /* BlockFire.isCollidable is false: the ray passes it and hits what it burns on */
	return is_solid(block) || is_model(block) || is_wall_sprite(block) || is_plant(block) || is_cross(block) || is_flat(block) || is_partial(block);
}

void update_target(void)
{
	f32 direction_x = sinf(yaw) * cosf(pitch);
	f32 direction_y = sinf(pitch);
	f32 direction_z = cosf(yaw) * cosf(pitch);
	int cell_x = floor_to_int(player_x), cell_y = floor_to_int(player_y), cell_z = floor_to_int(player_z);
	int previous_x = cell_x, previous_y = cell_y, previous_z = cell_z;
	int step_x = direction_x > 0.0f ? 1 : (direction_x < 0.0f ? -1 : 0);
	int step_y = direction_y > 0.0f ? 1 : (direction_y < 0.0f ? -1 : 0);
	int step_z = direction_z > 0.0f ? 1 : (direction_z < 0.0f ? -1 : 0);
	f32 delta_x = step_x ? fabsf(1.0f / direction_x) : 1.0e30f;
	f32 delta_y = step_y ? fabsf(1.0f / direction_y) : 1.0e30f;
	f32 delta_z = step_z ? fabsf(1.0f / direction_z) : 1.0e30f;
	f32 max_x = step_x > 0 ? (cell_x + 1.0f - player_x) * delta_x : (step_x < 0 ? (player_x - cell_x) * delta_x : 1.0e30f);
	f32 max_y = step_y > 0 ? (cell_y + 1.0f - player_y) * delta_y : (step_y < 0 ? (player_y - cell_y) * delta_y : 1.0e30f);
	f32 max_z = step_z > 0 ? (cell_z + 1.0f - player_z) * delta_z : (step_z < 0 ? (player_z - cell_z) * delta_z : 1.0e30f);
	f32 distance = 0.0f;
	target_valid = 0;
	if (spectator_mode) return;
	while (distance <= 6.0f) {
		if (cell_y < 0 || cell_y >= CHUNK_HEIGHT) return;
		if (targetable_at(cell_x, cell_y, cell_z)) {
			target_x = cell_x; target_y = cell_y; target_z = cell_z;
			place_x = previous_x; place_y = previous_y; place_z = previous_z;
			target_valid = 1;
			return;
		}
		previous_x = cell_x; previous_y = cell_y; previous_z = cell_z;
		if (max_x <= max_y && max_x <= max_z) { distance = max_x; max_x += delta_x; cell_x += step_x; }
		else if (max_y <= max_z) { distance = max_y; max_y += delta_y; cell_y += step_y; }
		else { distance = max_z; max_z += delta_z; cell_z += step_z; }
	}
}

/* Vanilla creative break repeats every 5 ticks while held, and placement every 4 ticks. */
#define CREATIVE_BREAK_DELAY 0.25f
#define PLACE_REPEAT_DELAY 0.2f
#define LOOK_RADIANS_PER_TICK 0.21f /* the view at 100%: 240 degrees a second, across and up and down alike */

/* Seconds until the next creative break and placement may repeat. */
static f32 break_delay;
static f32 place_delay;

/* ItemFlintAndSteel and BlockTNT.onBlockActivated: TNT is lit where it stands with the full fuse, any other block gets fire in the air cell in front of the clicked face. A fire with nothing to hold it is removed by its own first tick. */
static void use_flint_and_steel(void)
{
	const int steel = hand_item() == ITEM_FLINT_AND_STEEL;
	if (steel && block_at(target_x, target_y, target_z) == BLOCK_TNT) { /* a fire charge only sets fire to its side */
		set_block(target_x, target_y, target_z, BLOCK_AIR);
		tnt_prime(target_x + 0.5f, (f32)target_y, target_z + 0.5f, 80);
	} else if (place_y >= 0 && place_y < CHUNK_HEIGHT && block_at(place_x, place_y, place_z) == BLOCK_AIR) {
		sound_play_ignite();
		fire_light(place_x, place_y, place_z);
	}
	/* a strike costs the steel, and a fire charge is spent, even where nothing can burn */
	if (steel) hand_item_damage(1);
	else if (survival_active) consume_hand_item();
	hand_swing();
}

/* Set after a punch that put out a fire: that press must not also dig the block behind it. */
static int fire_punch;

/* Effects of finishing a food or drink, with vanilla's chances: rotten flesh and raw chicken may bring hunger, spider eyes and bad potatoes poison, a golden apple regeneration, milk clears everything. */
static u32 xorshift_value(void)
{
	static u32 s = 0x9E3779B9u;
	s ^= s << 13; s ^= s >> 17; s ^= s << 5;
	return s;
}

static void food_effects(int item)
{
	f32 r = (f32)(xorshift_value() & 1023u) / 1024.0f;
	switch (item) {
	case ITEM_ROTTEN_FLESH: if (r < 0.8f) effect_add(FX_HUNGER, 600, 0); break;
	case ITEM_RAW_CHICKEN: if (r < 0.3f) effect_add(FX_HUNGER, 600, 0); break;
	case ITEM_SPIDER_EYE: effect_add(FX_POISON, 100, 0); break;
	case ITEM_POISONOUS_POTATO: if (r < 0.6f) effect_add(FX_POISON, 100, 0); break;
	case ITEM_PUFFERFISH: effect_add(FX_HUNGER, 300, 2); effect_add(FX_POISON, 1200, 3); effect_add(FX_NAUSEA, 300, 0); break;
	/* ItemAppleGold: two yellow hearts for two minutes, then regeneration; the enchanted one also resists blows and fire */
	case ITEM_GOLDEN_APPLE: effect_add(FX_ABSORPTION, 2400, 0); effect_add(FX_REGEN, 100, 1); break;
	case ITEM_ENCHANTED_GOLDEN_APPLE: effect_add(FX_ABSORPTION, 2400, 0); effect_add(FX_REGEN, 600, 4); effect_add(FX_RESIST, 6000, 0); effect_add(FX_FIRE_RES, 6000, 0); break;
	case ITEM_MILK_BUCKET: effects_clear(); break;
	default: break;
	}
}

/* Holding place with food in hand eats it after 32 ticks (EntityPlayer.updateItemUse), with a bite sound every 4 ticks and a burp at the end. Food restores its points and a saturation of points * modifier * 2, capped at the food bar. A meal needs room in the bar unless the item is always edible. Milk drinks the same way, with no food. */
static f32 eat_time;
static int sneaking;
static int is_usable(int x, int y, int z);

f32 eating_ticks(void) { return eat_time * 20.0f; }

static void update_eating(u32 held, f32 seconds)
{
	static int eat_slot, eat_item;
	ItemStack *stack = &inventory[hotbar_selection];
	const ItemDef *def = item_def(hand_item());
	int potion = hand_item() == ITEM_POTION;
	int milk = hand_item() == ITEM_MILK_BUCKET || potion; /* a drink: no food, no crumbs, no burp */
	f32 before = eat_time;
	/* food is not for creative players, but they can drink */
	if (spectator_mode || inventory_open || (!def->food && !milk) || !(held & IN_PLACE) || (!milk && (!survival_active || (food >= FOOD_MAX && !(def->flags & IF_ALWAYS_EAT))))) {
		eat_time = 0.0f;
		return;
	}
	/* EntityPlayer.onUpdate stops a meal when the held stack is no longer the one being eaten; with the button still down the next one starts */
	if (eat_time > 0.0f && (eat_slot != hotbar_selection || eat_item != stack->item)) eat_time = before = 0.0f;
	if (eat_time == 0.0f) {
		/* a block that answers a press takes it instead of the mouth */
		if (target_valid && !(sneaking && stack->count) && is_usable(target_x, target_y, target_z)) return;
		eat_slot = hotbar_selection;
		eat_item = stack->item;
	}
	eat_time += seconds;
	/* a bite every 4 ticks while 25 or fewer of the 32 are left: at 8, 12, 16, 20, 24 and 28 ticks, six in all */
	if (eat_time > 0.35f && eat_time < 1.6f && (int)(eat_time * 5.0f) != (int)(before * 5.0f)) {
		if (milk) sound_play_swallow();
		else {
			/* EntityPlayer.updateItemUse: five crumbs of the item in front of the mouth with every bite */
			f32 fx = sinf(yaw) * cosf(pitch), fy = sinf(pitch), fz = cosf(yaw) * cosf(pitch);
			f32 rx = cosf(yaw), rz = -sinf(yaw);
			f32 ux = -sinf(yaw) * sinf(pitch), uy = cosf(pitch), uz = -cosf(yaw) * sinf(pitch);
			int k;
			sound_play_eat();
			for (k = 0; k < 5; ++k) {
				f32 sx = ((f32)(xorshift_value() & 1023u) / 1024.0f - 0.5f) * 0.3f, sy = -((f32)(xorshift_value() & 1023u) / 1024.0f) * 0.6f - 0.3f;
				f32 mx = ((f32)(xorshift_value() & 1023u) / 1024.0f - 0.5f) * 0.1f, my = ((f32)(xorshift_value() & 1023u) / 1024.0f) * 0.1f + 0.1f;
				spawn_item_crack(hand_item(), player_x + rx * sx + ux * sy + fx * 0.6f, player_y + uy * sy + fy * 0.6f, player_z + rz * sx + uz * sy + fz * 0.6f,
					rx * mx + ux * my, uy * my + 0.05f, rz * mx + uz * my);
			}
		}
	}
	if (eat_time < 1.6f) return;
	eat_time = 0.0f; /* Minecraft.runTick: a button held down goes on to the next one */
	food += (f32)def->food;
	if (food > FOOD_MAX) food = FOOD_MAX;
	saturation += (f32)def->food * ((f32)def->saturation / 10.0f) * 2.0f;
	if (saturation > food) saturation = food;
	if (def->food) sound_play_burp(); /* milk is drunk without a burp */
	food_effects(stack->item);
	if (potion) {
		int fx, ticks, amp;
		if (potion_effect(stack->wear, &fx, &ticks, &amp)) effect_add(fx, ticks, amp);
		hand_item_becomes(ITEM_GLASS_BOTTLE); /* the empty bottle stays in the hand */
	} else if (stack->item == ITEM_MUSHROOM_STEW) {
		stack->item = ITEM_BOWL; /* the stew leaves its bowl */
	} else if (stack->item == ITEM_MILK_BUCKET) {
		hand_item_becomes(ITEM_BUCKET);
	} else {
		consume_hand_item();
	}
}

/* The face a furnace or chest shows the player: the opposite of the look direction, as a face number. */
int facing_to_player(void)
{
	if (fabsf(cosf(yaw)) > fabsf(sinf(yaw))) return cosf(yaw) > 0.0f ? 3 : 2;
	return sinf(yaw) > 0.0f ? 4 : 5;
}

/* Right click with armour in hand puts it on when its slot is free. */
static int equip_armor(void)
{
	const ItemDef *def = item_def(hand_item());
	ItemStack *hand = &inventory[hotbar_selection];
	/* a head is set down as a block; it goes on only through the inventory */
	if (!def->armor_slot || armor[def->armor_slot - 1].count || (hand->item >= ITEM_SKULL_CREEPER && hand->item <= ITEM_SKULL_ZOMBIE)) return 0;
	armor[def->armor_slot - 1] = *hand;
	armor[def->armor_slot - 1].count = 1;
	if (survival_active) consume_hand_item();
	hand_swing();
	return 1;
}

static int sleeping, sleep_x, sleep_y, sleep_z; /* the head half of the bed */
static f32 sleep_ticks, wake_yaw, wake_pitch;
/* movement state a bed stops, defined with the movement below */
static int sprinting, sneaking;
static f32 h_vel_x, h_vel_z, kick_x, kick_z;

/* The instrument under a note block, as TileEntityNote picks it from the material below: rock a bass drum, sand and gravel a snare, glass a hat, wood a bass, anything else a harp. 0 harp, 1 bass drum, 2 snare, 3 hat, 4 bass. */
static int note_instrument(int below)
{
	const BlockDef *def = block_def(below);
	switch (below) {
	case BLOCK_SAND: case BLOCK_RED_SAND: case BLOCK_GRAVEL: case BLOCK_SOUL_SAND: return 2;
	case BLOCK_GLASS: case BLOCK_GLASS_PANE: case BLOCK_GLOWSTONE: case BLOCK_BEACON: return 3;
	case BLOCK_BEDROCK: case BLOCK_END_PORTAL_FRAME: return 1;
	/* Material.iron, anvil, web and snow, which want a tool but are not rock */
	case BLOCK_IRON_BLOCK: case BLOCK_GOLD_BLOCK: case BLOCK_DIAMOND_BLOCK: case BLOCK_EMERALD_BLOCK: case BLOCK_LAPIS_BLOCK: case BLOCK_REDSTONE_BLOCK:
	case BLOCK_IRON_DOOR: case BLOCK_IRON_BARS: case BLOCK_BREWING_STAND: case BLOCK_CAULDRON: case BLOCK_GOLD_PLATE: case BLOCK_IRON_PLATE: case BLOCK_HOPPER:
	case BLOCK_ANVIL: case BLOCK_ANVIL_X: case BLOCK_COBWEB: case BLOCK_SNOW: case BLOCK_SNOW_LAYER:
	/* these sound of wood and are made of something else */
	case BLOCK_PUMPKIN: case BLOCK_JACK_O_LANTERN: case BLOCK_MELON: case BLOCK_PUMPKIN_STEM: case BLOCK_MELON_STEM: case BLOCK_COCOA: case BLOCK_FIRE:
	case BLOCK_REDSTONE_TORCH_ON: case BLOCK_REDSTONE_TORCH_OFF: case BLOCK_LEVER: case BLOCK_WOOD_BUTTON: case BLOCK_STONE_BUTTON:
	case BLOCK_REPEATER_ON: case BLOCK_REPEATER_OFF: case BLOCK_COMPARATOR_ON: case BLOCK_COMPARATOR_OFF:
	case BLOCK_RAIL: case BLOCK_POWERED_RAIL: case BLOCK_DETECTOR_RAIL: case BLOCK_ACTIVATOR_RAIL: return 0;
	case BLOCK_NOTEBLOCK: case BLOCK_JUKEBOX: return 4;
	default: break;
	}
	if (is_torch(below)) return 0;
	if (below >= BLOCK_WHITE_STAINED_GLASS && below <= BLOCK_BLACK_STAINED_PANE) return 3;
	if (material_is_wood(below)) return 4;
	return (def->flags & BF_TOOL) ? 1 : 0;
}

/* TileEntityNote.triggerNote: sounds only with air above, and the note is kept per block. */
void play_note(int x, int y, int z)
{
	if (block_at(x, y + 1, z) != BLOCK_AIR) return;
	sound_play_note(note_instrument(block_at(x, y - 1, z)), bdata_get(x, y, z), (f32)x + 0.5f, (f32)y + 0.5f, (f32)z + 0.5f);
	spawn_note((f32)x + 0.5f, (f32)y + 1.2f, (f32)z + 0.5f, (f32)bdata_get(x, y, z) / 24.0f);
}

static int jukebox_x, jukebox_y, jukebox_z, jukebox_on;

/* A record is heard for 64 blocks around its jukebox, fading evenly with the distance. */
void jukebox_update(void)
{
	f32 dx, dy, dz;
	if (!jukebox_on) return;
	dx = (f32)jukebox_x - player_x;
	dy = (f32)jukebox_y - player_y;
	dz = (f32)jukebox_z - player_z;
	music_record_gain(1.0f - sqrtf(dx * dx + dy * dy + dz * dz) / 64.0f);
}

/* The record of a jukebox leaves it: the disc pops out and its music stops if it was the one playing. Called when the block goes or the disc is taken out. */
void jukebox_removed(int x, int y, int z, int data)
{
	if (data > 0) spawn_entity_item((f32)x + 0.5f, (f32)y + 1.0f, (f32)z + 0.5f, ITEM_RECORD_11 + data - 1, 1);
	if (jukebox_on && jukebox_x == x && jukebox_y == y && jukebox_z == z) {
		jukebox_on = 0;
		music_stop_record();
	}
}

/* Right click on a jukebox: with a disc inside it comes out, otherwise a disc in hand goes in and plays, with its title shown above the hotbar. Returns 1 when the press was used. */
static int use_jukebox(int x, int y, int z)
{
	static const char *const titles[12] = { "C418 - 11", "C418 - 13", "C418 - blocks", "C418 - cat", "C418 - chirp", "C418 - far", "C418 - mall", "C418 - mellohi", "C418 - stal", "C418 - strad", "C418 - wait", "C418 - ward" };
	int data = bdata_get(x, y, z), item = hand_item();
	if (data > 0) {
		bdata_set(x, y, z, 0);
		jukebox_removed(x, y, z, data);
		return 1;
	}
	if (item < ITEM_RECORD_11 || item > ITEM_RECORD_WARD) return 0;
	bdata_set(x, y, z, (u8)(item - ITEM_RECORD_11 + 1));
	if (survival_active) consume_hand_item();
	music_play_record(item - ITEM_RECORD_11);
	jukebox_on = 1; jukebox_x = x; jukebox_y = y; jukebox_z = z;
	{
		char text[40];
		snprintf(text, sizeof text, "Now playing: %s", titles[item - ITEM_RECORD_11]);
		show_status(text);
	}
	hand_swing();
	return 1;
}

/* BlockBed: the direction from foot to head is kept as a face number (2 +z, 3 -z, 4 -x, 5 +x), plus 8 on the head half. */
static void bed_step(int x, int y, int z, int *dx, int *dz)
{
	int dir = bdata_get(x, y, z) & 7;
	*dx = dir == 5 ? 1 : dir == 4 ? -1 : 0;
	*dz = dir == 2 ? 1 : dir == 3 ? -1 : 0;
}

/* BlockBed's safe exit: a cell round the head, then round the foot, with a floor under it and room for the body. */
int bed_safe_exit(int x, int y, int z, int *out_x, int *out_z)
{
	int k, i, j, dx, dz;
	bed_step(x, y, z, &dx, &dz);
	for (k = 0; k <= 1; ++k)
		for (i = x - dx * k - 1; i <= x - dx * k + 1; ++i)
			for (j = z - dz * k - 1; j <= z - dz * k + 1; ++j) {
				if (!is_solid(block_at(i, y - 1, j)) || is_collidable(block_at(i, y, j)) || is_collidable(block_at(i, y + 1, j))) continue; /* a bed itself is no place to stand */
				*out_x = i;
				*out_z = j;
				return 1;
			}
	return 0;
}

int player_sleeping(void)
{
	return sleeping;
}

/* EntityPlayer.wakeUpPlayer: up beside the bed, and set_spawn makes it the place to come back to. */
static void wake_up(int immediately, int set_spawn)
{
	int x = sleep_x, z = sleep_z, y = sleep_y;
	if (!sleeping) return;
	sleeping = 0;
	sleep_ticks = immediately ? 0.0f : 100.0f;
	if (block_at(sleep_x, sleep_y, sleep_z) == BLOCK_BED && !bed_safe_exit(sleep_x, sleep_y, sleep_z, &x, &z)) ++y;
	player_x = x + 0.5f;
	player_y = y + 0.1f + PLAYER_EYE_HEIGHT;
	player_z = z + 0.5f;
	yaw = wake_yaw;
	pitch = wake_pitch;
	velocity_y = 0.0f;
	fall_peak = player_y;
	if (set_spawn) {
		bed_set = 1;
		bed_x = sleep_x; bed_y = sleep_y; bed_z = sleep_z;
		show_status("Respawn point set"); /* the game says nothing before 1.15 */
	}
}

/* GuiSleepMP's Leave Bed button, which also sets the spawn. */
void leave_bed(void)
{
	wake_up(0, 1);
}

/* EntityPlayer.sleepInBedAt. */
static void use_bed(int x, int y, int z)
{
	int dx, dz;
	f32 feet = player_y - PLAYER_EYE_HEIGHT;
	if (sleeping) return;
	bed_step(x, y, z, &dx, &dz);
	if (!(bdata_get(x, y, z) & 8)) {
		x += dx;
		z += dz;
		if (block_at(x, y, z) != BLOCK_BED) return;
	}
	if (!has_sky()) {
		/* BlockBed.onBlockActivated where nobody can sleep */
		set_block(x, y, z, BLOCK_AIR);
		if (block_at(x - dx, y, z - dz) == BLOCK_BED) set_block(x - dx, y, z - dz, BLOCK_AIR);
		explosion_flaming(x + 0.5f, y + 0.5f, z + 0.5f, 5.0f);
		return;
	}
	if ((sky_subtracted() < 4)) {
		show_status("You can only sleep at night");
		return;
	}
	if (fabsf(player_x - (f32)x) > 3.0f || fabsf(feet - (f32)y) > 2.0f || fabsf(player_z - (f32)z) > 3.0f) return;
	if (mobs_monster_near(x, y, z)) {
		show_status("You may not rest now, there are monsters nearby");
		return;
	}
	boats_dismount();
	carts_dismount();
	mobs_dismount();
	sleeping = 1;
	sleep_ticks = 0.0f;
	sleep_x = x; sleep_y = y; sleep_z = z;
	wake_yaw = yaw;
	wake_pitch = pitch;
	/* EntityRenderer.orientCamera: lying toward the head end, looking level down the bed to its foot */
	player_x = x + 0.5f + 0.4f * (f32)dx;
	player_y = y + 1.0575f;
	player_z = z + 0.5f + 0.4f * (f32)dz;
	yaw = atan2f((f32)-dx, (f32)-dz);
	pitch = 0.0f;
	velocity_y = 0.0f;
	h_vel_x = h_vel_z = kick_x = kick_z = 0.0f;
	sprinting = 0;
	sneaking = 0;
	sneak_latched = 0;
	view_sneak_dip = 0.0f;
	fall_peak = player_y;
}

/* A hundred ticks asleep skips to the next morning and clears the weather; the dark lifts over the ten ticks after waking. */
void update_sleep(f32 ticks)
{
	if (!sleeping) {
		if (sleep_ticks > 0.0f) {
			sleep_ticks += ticks;
			if (sleep_ticks >= 110.0f) sleep_ticks = 0.0f;
		}
		return;
	}
	sleep_ticks += ticks;
	if (sleep_ticks > 100.0f) sleep_ticks = 100.0f;
	if (block_at(sleep_x, sleep_y, sleep_z) != BLOCK_BED) {
		wake_up(1, 0);
	} else if ((sky_subtracted() < 4)) {
		wake_up(0, 1);
	} else if (sleep_ticks >= 100.0f) {
		u64 day = millisecs_to_ticks(DAY_LENGTH_MS);
		day_epoch -= day - diff_ticks(day_epoch, gettime()) % day;
		wake_up(0, 1);
		weather_clear();
	}
}

/* GuiIngame: the screen darkens over the hundred ticks, to 220 of 255 of a very dark blue. */
f32 sleep_fade(void)
{
	f32 f = sleep_ticks / 100.0f;
	if (f > 1.0f) f = 1.0f - (sleep_ticks - 100.0f) / 10.0f;
	return f < 0.0f ? 0.0f : f * (220.0f / 255.0f);
}

/* Places a bed: the foot on the clicked top face, the head one cell ahead of the player, both on solid ground. */
static int place_bed(void)
{
	int dir, sx, sz, hx, hz;
	if (!(place_x == target_x && place_z == target_z && place_y == target_y + 1)) return 0;
	if (fabsf(cosf(yaw)) > fabsf(sinf(yaw))) { dir = cosf(yaw) > 0.0f ? 2 : 3; }
	else { dir = sinf(yaw) > 0.0f ? 5 : 4; }
	sx = dir == 5 ? 1 : dir == 4 ? -1 : 0;
	sz = dir == 2 ? 1 : dir == 3 ? -1 : 0;
	hx = place_x + sx; hz = place_z + sz;
	if (block_at(place_x, place_y, place_z) != BLOCK_AIR || block_at(hx, place_y, hz) != BLOCK_AIR) return 0;
	if (!is_solid(block_at(place_x, place_y - 1, place_z)) || !is_solid(block_at(hx, place_y - 1, hz))) return 0;
	set_block(place_x, place_y, place_z, BLOCK_BED);
	set_block(hx, place_y, hz, BLOCK_BED);
	bdata_set(place_x, place_y, place_z, (u8)dir);
	bdata_set(hx, place_y, hz, (u8)(dir | 8));
	mark_neighbourhood_dirty(place_x, place_z);
	mark_neighbourhood_dirty(hx, hz);
	if (survival_active) consume_hand_item();
	hand_swing();
	return 1;
}

/* Item.getMovingObjectPositionFromPlayer with fluids: the first still source, 1, or block, 0, within five blocks along the look. Flowing water does not stop it. */
static int look_at_fluid(int *x, int *y, int *z)
{
	f32 dx = sinf(yaw) * cosf(pitch), dy = sinf(pitch), dz = cosf(yaw) * cosf(pitch), t;
	for (t = 0.0f; t < 5.0f; t += 0.05f) {
		int b;
		*x = floor_to_int(player_x + dx * t);
		*y = floor_to_int(player_y + dy * t);
		*z = floor_to_int(player_z + dz * t);
		b = block_at(*x, *y, *z);
		if (b == BLOCK_WATER_SOURCE || b == BLOCK_LAVA_SOURCE) return 1;
		if (target_valid && *x == target_x && *y == target_y && *z == target_z) return 0;
	}
	return 0;
}

/* ItemBucket.tryPlaceContainedLiquid: into any cell that is not solid. What stands there breaks and drops. */
static int pour_bucket(int x, int y, int z, int fluid)
{
	int b;
	if (y < 0 || y >= CHUNK_HEIGHT) return 0;
	b = block_at(x, y, z);
	if (is_collidable(b)) return 0;
	if (b == fluid) return 1; /* the bucket is emptied all the same */
	if (b != BLOCK_AIR && !is_fluid(b) && b != BLOCK_FIRE) {
		int count, drop = block_natural_drop(b, &count);
		if (survival_active && drop != BLOCK_AIR && count > 0) spawn_entity_item(x + 0.5f, y + 0.5f, z + 0.5f, drop, count);
	}
	if (fluid == BLOCK_WATER_SOURCE && in_nether()) water_steams(x, y, z);
	else set_block(x, y, z, (BlockId)fluid);
	return 1;
}

/* ItemBucket and ItemGlassBottle, all without a sound. An empty bucket takes a source, a bottle fills from one and leaves it, a full bucket looks through fluids and pours in front of the block it meets. Returns 1 when something was filled or poured. */
static int use_bucket(void)
{
	int item = hand_item(), x, y, z;
	if (item == ITEM_WATER_BUCKET || item == ITEM_LAVA_BUCKET) {
		if (!target_valid || !pour_bucket(place_x, place_y, place_z, item == ITEM_WATER_BUCKET ? BLOCK_WATER_SOURCE : BLOCK_LAVA_SOURCE)) return 0;
		hand_item_becomes(ITEM_BUCKET);
	} else {
		int water;
		if (!look_at_fluid(&x, &y, &z)) return 0;
		water = block_at(x, y, z) == BLOCK_WATER_SOURCE;
		if (item == ITEM_GLASS_BOTTLE) {
			if (!water) return 0;
			if (survival_active) hand_item_becomes(ITEM_POTION);
			else inventory_give(ITEM_POTION, 1); /* ItemGlassBottle hands the full one over in creative too */
		} else {
			set_block(x, y, z, BLOCK_AIR);
			hand_item_becomes(water ? ITEM_WATER_BUCKET : ITEM_LAVA_BUCKET);
		}
	}
	hand_swing();
	return 1;
}

/* ItemLilyPad: laid on the still water in view, under open air. */
static void place_lily_pad(void)
{
	int x, y, z;
	if (!look_at_fluid(&x, &y, &z) || block_at(x, y, z) != BLOCK_WATER_SOURCE || y + 1 >= CHUNK_HEIGHT || block_at(x, y + 1, z) != BLOCK_AIR) return;
	set_block(x, y + 1, z, BLOCK_LILY_PAD);
	if (survival_active) consume_hand_item();
	hand_swing();
}

static void hatch_egg(int kind, f32 x, f32 y, f32 z)
{
	if (!mobs_use_egg(kind, inventory[hotbar_selection].name, x, y, z)) return;
	hand_swing();
	if (survival_active) consume_hand_item();
}

/* Uses of the held item on the targeted block: hoe, seeds, bone meal. Returns 1 when the press was taken. */
static int use_item_on_target(void)
{
	int item = hand_item();
	const ItemDef *def = item_def(item);
	if (item == ITEM_BED) {
		place_bed();
		return 1;
	}
	if (def->tool == TOOL_HOE) {
		if (place_y >= target_y && farm_use_hoe(target_x, target_y, target_z)) hand_swing(); /* any side but the bottom */
		return 1;
	}
	if (item == ITEM_DYE_WHITE) {
		if (farm_bonemeal(target_x, target_y, target_z)) {
			spawn_bonemeal(target_x, target_y, target_z);
			hand_swing();
			return 1;
		}
		return 0;
	}
	if (item == ITEM_WHEAT_SEEDS || item == ITEM_PUMPKIN_SEEDS || item == ITEM_MELON_SEEDS || item == ITEM_CARROT || item == ITEM_POTATO || item == ITEM_NETHER_WART) {
		if (place_x == target_x && place_z == target_z && place_y == target_y + 1 && farm_plant(item, place_x, place_y, place_z)) hand_swing();
		return item != ITEM_CARROT && item != ITEM_POTATO ? 1 : 0; /* carrots and potatoes are food: when they cannot be planted the press falls through */
	}
	return 0;
}

/* Blocks that take the use press themselves, so what is held is not used on them. */
static int is_usable(int x, int y, int z)
{
	const int block = block_at(x, y, z);
	return device_usable(block) || block == BLOCK_BED || block == BLOCK_NOTEBLOCK || (block == BLOCK_JUKEBOX && (bdata_get(x, y, z) || (hand_item() >= ITEM_RECORD_11 && hand_item() <= ITEM_RECORD_WARD))) ||
		block == BLOCK_CRAFTING_TABLE || block == BLOCK_FURNACE || block == BLOCK_FURNACE_LIT || block == BLOCK_CHEST ||
		block == BLOCK_ENCHANTING_TABLE || block == BLOCK_BREWING_STAND || block == BLOCK_ANVIL || block == BLOCK_ANVIL_X || block == BLOCK_DRAGON_EGG || block == BLOCK_BEACON || decor_takes(block, x, y, z) || redstone_usable(block);
}

/* ItemSword: holding place with a sword raises it. A block that answers a press takes the press first. */
static int blocking;
static int sneaking;

int player_blocking(void)
{
	return blocking;
}

void update_blocking(u32 held)
{
	const ItemStack *stack = &inventory[hotbar_selection];
	int sword = stack->count && !is_block_item(stack->item) && item_def(stack->item)->tool == TOOL_SWORD;
	int usable = target_valid && is_usable(target_x, target_y, target_z);
	if (!sword || !(held & IN_PLACE) || inventory_open || spectator_mode) blocking = 0;
	else if (!usable) blocking = 1;
}

/* What the hand holds goes into the cell the target points at. */
static void place_held(u32 pressed)
{
	if (inventory[hotbar_selection].count && (pressed & IN_PLACE) && rail_place(hand_item())) { place_delay = PLACE_REPEAT_DELAY; return; }
	if (inventory[hotbar_selection].count && (pressed & IN_PLACE) && redstone_place(hand_item())) { place_delay = PLACE_REPEAT_DELAY; return; }
	if (inventory[hotbar_selection].count && decor_place(hand_item(), pressed)) { place_delay = PLACE_REPEAT_DELAY; return; }
	{
		int block = selected_block;
		int below = block_at(place_x, place_y - 1, place_z);
		if (hand_item() == ITEM_SIGN) block = BLOCK_SIGN_STANDING;
		if (block == BLOCK_STONE_BUTTON || block == BLOCK_TRAPDOOR || block == BLOCK_FENCE_GATE || block == BLOCK_SIGN_STANDING || is_door(block)) {
			if (device_place(block)) place_delay = PLACE_REPEAT_DELAY;
			return;
		}
		/* a vine set down right under a block hangs from it, not from a wall */
		const int hangs = block == BLOCK_VINE && place_y > target_y && place_y + 1 < CHUNK_HEIGHT && solid_at(place_x, place_y + 1, place_z);
		if (hangs) block = BLOCK_VINE_NORTH;
		else if (is_wall_item(block) || is_shape_item(block)) block = block_for_placement(block);
		if (block == BLOCK_ANVIL && fabsf(cosf(yaw)) > fabsf(sinf(yaw))) block = BLOCK_ANVIL_X; /* the horn points to the player's side, as in vanilla */
		if (block == BLOCK_AIR || (is_plant(block) && !plant_can_stand(block, place_x, place_y, place_z))) return;
		/* BlockMushroom.canBlockStay: only in shade, except on mycelium and podzol */
		if ((block == BLOCK_RED_MUSHROOM || block == BLOCK_BROWN_MUSHROOM) && below != BLOCK_MYCELIUM && below != BLOCK_PODZOL &&
			(light_level_at(LIGHT_SKY, place_x, place_y, place_z) >= 13 || light_level_at(LIGHT_BLOCK, place_x, place_y, place_z) >= 13)) return;
		if (is_flat(block) && !(is_fluid(below) && fluid_kind(below) == FLUID_WATER)) return;
		if (place_y >= 0 && place_y < CHUNK_HEIGHT && replaceable_block(block_at(place_x, place_y, place_z)) &&
			!block_overlaps_player(place_x, place_y, place_z)) {
			if (block == BLOCK_FIRE) fire_light(place_x, place_y, place_z);
			else set_block(place_x, place_y, place_z, (BlockId)block);
			if (is_vine(block)) vine_set(place_x, place_y, place_z, hangs ? 0 : 1 << wall_side(block));
			/* a used anvil item carries its damage back into the world */
			if (block == BLOCK_ANVIL || block == BLOCK_ANVIL_X) { bdata_set(place_x, place_y, place_z, inventory[hotbar_selection].wear); mark_neighbourhood_dirty(place_x, place_z); }
			if (block == BLOCK_FURNACE || block == BLOCK_CHEST || block == BLOCK_PUMPKIN) { bdata_set(place_x, place_y, place_z, (u8)facing_to_player()); mark_neighbourhood_dirty(place_x, place_z); }
			if (block == BLOCK_END_PORTAL_FRAME) {
				/* it faces whoever set it down */
				int face = facing_to_player();
				bdata_set(place_x, place_y, place_z, (u8)(face == 2 ? 3 : face == 3 ? 2 : face == 4 ? 0 : 1));
			}
			if (block_def(block)->flags & BF_AXIS) {
				/* BlockRotatedPillar: it lies along the side that was clicked */
				bdata_set(place_x, place_y, place_z, place_x != target_x ? 1 : place_z != target_z ? 2 : 0);
				mark_neighbourhood_dirty(place_x, place_z);
			}
			if (farm_is_grower(block)) { bdata_set(place_x, place_y, place_z, 0); farm_register(place_x, place_y, place_z); }
			if (is_leaf_block(block)) bdata_set(place_x, place_y, place_z, 1); /* leaves set down by hand never decay */
			sound_play_place(block);
			if (block == BLOCK_PUMPKIN) mobs_try_build_golem(place_x, place_y, place_z);
			if (block == BLOCK_BEACON) beacon_placed(place_x, place_y, place_z);
			hand_swing();
			if (survival_active) consume_hand_item();
			place_delay = PLACE_REPEAT_DELAY;
		}
	}
}

/* World.canPlaceEntityOnSide: what is used on grass, a fern, a dead bush or a vine takes the place of the plant itself. Doors, signs, beds, heads and redstone still go beside it. */
static int target_gives_way(void)
{
	const int block = block_at(target_x, target_y, target_z), item = hand_item();
	if (block != BLOCK_TALL_GRASS && block != BLOCK_FERN && block != BLOCK_DEAD_BUSH && !is_vine(block)) return 0;
	return item != ITEM_REDSTONE && item != ITEM_SIGN && item != ITEM_WOODEN_DOOR && item != ITEM_IRON_DOOR && item != ITEM_BED && !(item >= ITEM_SKULL_CREEPER && item <= ITEM_SKULL_ZOMBIE);
}

/* Survival mines over time and places the hotbar item. Creative breaks repeat while held. Placing repeats while held. A door is opened or closed by a press instead of placing. */
void interact_with_target(u32 pressed, u32 held, f32 seconds)
{
	/* a press, or a button held down long enough to count as the next one, for what is laid, sown or thrown one after another */
	const u32 use = pressed & (IN_PLACE | IN_USE_AGAIN) ? IN_PLACE : 0;
	if ((pressed | held) & IN_DESTROY) hand_swing();
	selected_block = hand_block();
	/* sneaking with something in hand uses it on a block instead of opening or working the block */
	int use_blocks = !(sneaking && inventory[hotbar_selection].count);
	if (break_delay > 0.0f) break_delay -= seconds;
	if (place_delay > 0.0f) place_delay -= seconds;
	update_eating(held, seconds);
	if (pressed & IN_PLACE) {
		int item = hand_item();
		if (!(use_blocks && target_valid && is_usable(target_x, target_y, target_z))) {
			if (item_def(item)->armor_slot && equip_armor()) return;
			if (item == ITEM_BUCKET || item == ITEM_WATER_BUCKET || item == ITEM_LAVA_BUCKET || item == ITEM_GLASS_BOTTLE) {
				if (use_bucket() || item != ITEM_GLASS_BOTTLE) return;
			}
			if (hand_spawn_egg() >= 0 && !target_valid) {
				int x, y, z;
				if (look_at_fluid(&x, &y, &z)) hatch_egg(hand_spawn_egg(), x + 0.5f, (f32)y, z + 0.5f); /* and onto open water or lava */
				return;
			}
			if (item == BLOCK_LILY_PAD) {
				place_lily_pad();
				return;
			}
			if (item == ITEM_CARROT_ON_A_STICK && mobs_riding()) {
				mobs_carrot_boost();
				return;
			}
			if (item == ITEM_BOAT) {
				boats_place();
				return;
			}
			if (carts_place(item)) return;
			if (relics_use_item(pressed)) return;
			if (books_use(pressed)) return;
			if (item == ITEM_ENDER_EYE && target_valid && block_at(target_x, target_y, target_z) == BLOCK_END_PORTAL_FRAME) {
				if ((pressed & IN_PLACE) && structures_place_eye(target_x, target_y, target_z)) {
					hand_swing();
					if (survival_active) consume_hand_item();
				}
				return;
			}
			if (projectile_use(item)) return;
			if (item == ITEM_FISHING_ROD) {
				fishing_use();
				return;
			}
		}
	}
	if ((pressed & IN_USE_AGAIN) && !(use_blocks && target_valid && is_usable(target_x, target_y, target_z)) &&
		(hand_item() == ITEM_SNOWBALL || hand_item() == ITEM_EGG || hand_item() == ITEM_EXPERIENCE_BOTTLE) && projectile_use(hand_item())) return;
	if (!target_valid) {
		break_progress = 0.0f;
		return;
	}
	if (!((pressed | held) & IN_DESTROY)) fire_punch = 0;
	if ((pressed & IN_DESTROY) && block_at(place_x, place_y, place_z) == BLOCK_FIRE) {
		/* World.extinguishFire: punching a block puts out the fire on the face that was hit, with a fizz and no debris. The block behind it is left alone until the button is let go. */
		set_block(place_x, place_y, place_z, BLOCK_AIR);
		sound_play_extinguish();
		fire_punch = 1;
	}
	if (((pressed & IN_DESTROY) && survival_active) || (use_blocks && (pressed & IN_PLACE))) redstone_ore_touched(target_x, target_y, target_z);
	if (fire_punch) {
		break_progress = 0.0f;
	} else if (survival_active) {
		survival_mine(held, seconds);
	} else if (((pressed | held) & IN_DESTROY) && break_delay <= 0.0f) {
		int block = block_at(target_x, target_y, target_z);
		set_block(target_x, target_y, target_z, BLOCK_AIR);
		spawn_break_particles(block, target_x, target_y, target_z);
		sound_play_break(block);
		target_valid = 0;
		break_delay = CREATIVE_BREAK_DELAY;
		return;
	}
	if (use_blocks && device_usable(block_at(target_x, target_y, target_z))) {
		if (pressed & IN_PLACE) device_use(target_x, target_y, target_z);
		return;
	}
	/* BlockDragonEgg: a punch outside creative, or a use, sends it off instead */
	if (block_at(target_x, target_y, target_z) == BLOCK_DRAGON_EGG && (((pressed & IN_DESTROY) && survival_active) || (use_blocks && (pressed & IN_PLACE)))) {
		dragon_egg_teleport(target_x, target_y, target_z);
		return;
	}
	if (use_blocks) {
		int tb = block_at(target_x, target_y, target_z);
		if (tb == BLOCK_MOB_SPAWNER && (pressed & IN_PLACE) && spawner_use(target_x, target_y, target_z)) return;
		if (redstone_usable(tb)) {
			if (pressed & IN_PLACE) redstone_use(target_x, target_y, target_z);
			return;
		}
		if (decor_takes(tb, target_x, target_y, target_z)) {
			if (pressed & IN_PLACE) decor_use(target_x, target_y, target_z);
			return;
		}
		if (tb == BLOCK_BED) {
			if (pressed & IN_PLACE) use_bed(target_x, target_y, target_z);
			return;
		}
		if (tb == BLOCK_NOTEBLOCK) {
			if (pressed & IN_PLACE) {
				/* BlockNote.onBlockActivated: one step up the two octaves, then it sounds */
				bdata_set(target_x, target_y, target_z, (u8)((bdata_get(target_x, target_y, target_z) + 1) % 25));
				play_note(target_x, target_y, target_z);
				return;
			}
			if (pressed & IN_DESTROY) play_note(target_x, target_y, target_z); /* BlockNote.onBlockClicked */
		}
		if (tb == BLOCK_JUKEBOX && (pressed & IN_PLACE) && use_jukebox(target_x, target_y, target_z)) return;
		if (tb == BLOCK_ENCHANTING_TABLE || tb == BLOCK_ANVIL || tb == BLOCK_ANVIL_X) {
			if (pressed & IN_PLACE) container_open_at(tb == BLOCK_ENCHANTING_TABLE ? UI_ENCHANT : UI_ANVIL, target_x, target_y, target_z);
			return;
		}
		if (tb == BLOCK_BEACON) {
			if (pressed & IN_PLACE) {
				TileEntity *te = tile_open(target_x, target_y, target_z, TILE_BEACON);
				if (te) container_open(UI_BEACON, te);
			}
			return;
		}
		if (tb == BLOCK_BREWING_STAND) {
			if (pressed & IN_PLACE) {
				TileEntity *te = tile_open(target_x, target_y, target_z, TILE_BREWING);
				if (te) container_open(UI_BREWING, te);
			}
			return;
		}
		if (is_fence(tb) && (pressed & IN_PLACE) && mobs_post_use(target_x, target_y, target_z)) return;
		if (tb == BLOCK_CRAFTING_TABLE || tb == BLOCK_FURNACE || tb == BLOCK_FURNACE_LIT || tb == BLOCK_CHEST) {
			/* a block with a screen takes the press; a chest with a solid block on it stays shut */
			if (pressed & IN_PLACE) {
				if (tb == BLOCK_CRAFTING_TABLE) container_open(UI_TABLE, NULL);
				else if (tb == BLOCK_CHEST) {
					if (!is_solid(block_at(target_x, target_y + 1, target_z)) && !mobs_cat_on(target_x, target_y, target_z)) {
						TileEntity *te = tile_open(target_x, target_y, target_z, TILE_CHEST);
						if (te) container_open(UI_CHEST, te);
					}
				} else {
					TileEntity *te = tile_open(target_x, target_y, target_z, TILE_FURNACE);
					if (te) container_open(UI_FURNACE, te);
				}
			}
			return;
		}
	}
	if (use && place_delay <= 0.0f && ((pressed & IN_PLACE) || hand_item() != ITEM_BED) && use_item_on_target()) return;
	if (place_delay <= 0.0f && decor_use_item((int)use)) { place_delay = PLACE_REPEAT_DELAY; return; }
	if (!target_valid || !((pressed | held) & IN_PLACE) || place_delay > 0.0f) return;
	if (inventory[hotbar_selection].count && (inventory[hotbar_selection].item == ITEM_FLINT_AND_STEEL || inventory[hotbar_selection].item == ITEM_FIRE_CHARGE)) {
		if (pressed & IN_PLACE) use_flint_and_steel();
		return;
	}
	{
		int egg = hand_spawn_egg();
		if (egg >= 0) {
			if ((pressed & IN_PLACE) && place_y >= 0 && place_y < CHUNK_HEIGHT) hatch_egg(egg, place_x + 0.5f, place_y + (place_y > target_y && is_fence(block_at(target_x, target_y, target_z)) ? 0.5f : 0.0f), place_z + 0.5f);
			return;
		}
	}
	if (target_gives_way() && (place_x != target_x || place_y != target_y || place_z != target_z)) {
		/* the same click, aimed from the plant's own cell at what lies behind it */
		const int was[6] = { target_x, target_y, target_z, place_x, place_y, place_z };
		target_x = was[0] * 2 - was[3]; target_y = was[1] * 2 - was[4]; target_z = was[2] * 2 - was[5];
		place_x = was[0]; place_y = was[1]; place_z = was[2];
		place_held(use);
		target_x = was[0]; target_y = was[1]; target_z = was[2];
		place_x = was[3]; place_y = was[4]; place_z = was[5];
		return;
	}
	place_held(use);
}

const char *placeable_block_name(int block);

int solid_at(int x, int y, int z)
{
	return is_solid(block_at(x, y, z));
}

/* True when the player box at x, feet, z overlaps a BF_COLLIDE model box in cell (bx, by, bz). */
/* True when a box of half width hw and height h, standing at x, feet, z, overlaps a collidable model block (slab, stair, fence, door, anvil...) in the cell. */
int block_model_hits(int bx, int by, int bz, f32 x, f32 feet, f32 z, f32 hw, f32 h)
{
	int block = block_at(bx, by, bz);
	ModelBox boxes[FENCE_MAX_BOXES];
	int count, box;
	if (!is_model(block) || !(block_def(block)->flags & BF_COLLIDE) || !device_collides(block, bx, by, bz)) return 0;
	count = model_bound_boxes(block, model_links(block, bx, by, bz), boxes);
	for (box = 0; box < count; ++box) {
		f32 lo[3], hi[3];
		model_bounds(block, &boxes[box], lo, hi);
		if (x + hw > bx + lo[0] && x - hw < bx + hi[0] &&
			z + hw > bz + lo[2] && z - hw < bz + hi[2] &&
			feet < by + hi[1] && feet + h > by + lo[1]) return 1;
	}
	return 0;
}

static int model_collides(int bx, int by, int bz, f32 x, f32 feet, f32 z)
{
	return block_model_hits(bx, by, bz, x, feet, z, PLAYER_RADIUS, PLAYER_HEIGHT);
}

/* Highest box top, in block units above cell (bx, by, bz), of a BF_COLLIDE model under the player footprint at x, z. Returns 0 when none. */
static f32 model_top_under(int block, int bx, int by, int bz, f32 x, f32 z, f32 hw)
{
	ModelBox boxes[FENCE_MAX_BOXES];
	int count, box;
	f32 top = 0.0f;
	if (!is_model(block) || !(block_def(block)->flags & BF_COLLIDE) || !device_collides(block, bx, by, bz)) return 0.0f;
	count = model_bound_boxes(block, model_links(block, bx, by, bz), boxes);
	for (box = 0; box < count; ++box) {
		f32 lo[3], hi[3];
		model_bounds(block, &boxes[box], lo, hi);
		if (x + hw > bx + lo[0] && x - hw < bx + hi[0] &&
			z + hw > bz + lo[2] && z - hw < bz + hi[2] && hi[1] > top) top = hi[1];
	}
	return top;
}

static int collides_at(f32 x, f32 feet, f32 z)
{
	int x0 = floor_to_int(x - PLAYER_RADIUS);
	int x1 = (int)ceilf(x + PLAYER_RADIUS) - 1;
	int y0 = floor_to_int(feet + 0.001f);
	int y1 = (int)ceilf(feet + PLAYER_HEIGHT - 0.001f) - 1;
	int z0 = floor_to_int(z - PLAYER_RADIUS);
	int z1 = (int)ceilf(z + PLAYER_RADIUS) - 1;
	int block_x, block_y, block_z;
	for (block_x = x0; block_x <= x1; ++block_x)
		for (block_y = y0; block_y <= y1; ++block_y)
			for (block_z = z0; block_z <= z1; ++block_z)
				if (solid_at(block_x, block_y, block_z) || model_collides(block_x, block_y, block_z, x, feet, z)) return 1;
	return boats_block(x, feet, z);
}

/* Highest top under the feet, or -1. Solids, snow layers and lily pads all count. Cells whose origin is above the feet are skipped. */
/* The top of the highest surface under a box of half width hw whose feet are at the given height, or -1. Partial and model blocks count by their real tops. */
f32 body_surface_below(f32 x, f32 feet, f32 z, f32 hw)
{
	int x0 = floor_to_int(x - hw);
	int x1 = (int)ceilf(x + hw) - 1;
	int z0 = floor_to_int(z - hw);
	int z1 = (int)ceilf(z + hw) - 1;
	int top = floor_to_int(feet + 0.01f);
	f32 surface = -1.0f;
	int block_x, block_y, block_z;
	if (top > CHUNK_HEIGHT - 1) top = CHUNK_HEIGHT - 1;
	for (block_x = x0; block_x <= x1; ++block_x)
		for (block_z = z0; block_z <= z1; ++block_z)
			for (block_y = top; block_y >= 0; --block_y) {
				int block = block_at(block_x, block_y, block_z);
				f32 height = is_model(block) && (block_def(block)->flags & BF_COLLIDE) ? model_top_under(block, block_x, block_y, block_z, x, z, hw) : block_height(block);
				if (height <= 0.0f) continue;
				/* A top above the feet is a wall beside the player, not ground under it. */
				if (block_y + height > feet + 0.01f) continue;
				if (block_y + height > surface) surface = block_y + height;
				break;
			}
	return surface;
}

static f32 highest_surface_below(f32 x, f32 feet, f32 z)
{
	return body_surface_below(x, feet, z, PLAYER_RADIUS);
}

/* Surface height to walk up onto at x, z when the move from feet is blocked. Returns -1 when the ledge is taller than STEP_HEIGHT or not clear above. */
static f32 step_up_surface(f32 x, f32 feet, f32 z)
{
	f32 top;
	if (collides_at(x, feet + STEP_HEIGHT, z)) return -1.0f;
	top = highest_surface_below(x, feet + STEP_HEIGHT, z);
	if (top <= feet + 0.001f || top > feet + STEP_HEIGHT) return -1.0f;
	return top;
}

static f32 lowest_ceiling_above(f32 x, f32 head, f32 z)
{
	int x0 = floor_to_int(x - PLAYER_RADIUS);
	int x1 = (int)ceilf(x + PLAYER_RADIUS) - 1;
	int z0 = floor_to_int(z - PLAYER_RADIUS);
	int z1 = (int)ceilf(z + PLAYER_RADIUS) - 1;
	int start = (int)ceilf(head - 0.05f);
	f32 ceiling = (f32)CHUNK_HEIGHT + 1.0f;
	int block_x, block_y, block_z;
	if (start < 0) start = 0;
	for (block_x = x0; block_x <= x1; ++block_x)
		for (block_z = z0; block_z <= z1; ++block_z)
			for (block_y = start; block_y < CHUNK_HEIGHT; ++block_y)
				if (solid_at(block_x, block_y, block_z)) {
					if ((f32)block_y < ceiling) ceiling = (f32)block_y;
					break;
				}
	return ceiling;
}



const char *placeable_block_name(int block)
{
	const char *name = block_def(block)->name;
	return name ? name : "?";
}

/* A ladder or a vine with a solid block behind it, which is what the body climbs up along. */
static int against_wall(int x, int y, int z)
{
	const int block = block_at(x, y, z);
	int side, walls;
	if (!is_climbable(block)) return 0;
	walls = is_vine(block) ? vine_walls(block, x, y, z) : 1 << wall_side(block);
	for (side = 0; side < 4; ++side)
		if ((walls & (1 << side)) && is_solid(block_at(x + wall_dx[side], y, z + wall_dz[side]))) return 1;
	return 0;
}

/* Moves the player to the spawn column once its chunks are loaded. */
int bed_set, bed_x, bed_y, bed_z;

/* Puts the player at a feet position, as an ender pearl does: the fall so far is forgotten. */
/* Entity.dismountEntity: a free spot over solid ground beside the mount, else over water or a lower floor, else on top of it. y is the mount's own position. */
void player_dismount_beside(f32 x, f32 y, f32 z, f32 top)
{
	f32 best_x = x, best_y = top, best_z = z;
	int i, j, cy = floor_to_int(y);
	for (i = -1; i <= 1; ++i)
		for (j = -1; j <= 1; ++j) {
			int cx = floor_to_int(x + i), cz = floor_to_int(z + j), below;
			if ((!i && !j) || collides_at(x + i, y + 1.0f, z + j)) continue;
			if (solid_at(cx, cy, cz)) {
				player_teleport(x + i, y + 1.0f, z + j);
				return;
			}
			below = block_at(cx, cy - 1, cz);
			if (solid_at(cx, cy - 1, cz) || (is_fluid(below) && fluid_kind(below) == FLUID_WATER)) {
				best_x = x + i;
				best_y = y + 1.0f;
				best_z = z + j;
			}
		}
	player_teleport(best_x, best_y, best_z);
}

void player_teleport(f32 x, f32 feet, f32 z)
{
	boats_leave();
	carts_leave();
	mobs_leave();
	player_x = x;
	player_y = feet + PLAYER_EYE_HEIGHT;
	player_z = z;
	velocity_y = 0.0f;
	fall_peak = player_y;
	unstick_player();
}

/* EnchantmentProtection.getFireTimeForEntity: Fire Protection shortens how long the player burns. */
static f32 burn_time(f32 ticks)
{
	return ticks - floorf(ticks * (f32)armor_ench(EN_FIRE_PROTECTION) * 0.15f);
}

static f32 hurt_invuln, hurt_last;
static f32 hurt_front, death_ticks; /* how much of the last blow came from ahead, and how long the player has been dead */

void player_struck(void)
{
	if (!survival_active) return;
	hurt_player(5.0f);
	if (effect_amp(FX_FIRE_RES) < 0) player_burn_ticks = burn_time(160.0f);
} /* hurtResistantTime and lastDamage of the player */
static f32 kick_x, kick_z; /* knockback velocity, blocks per tick */
static f32 kick_move_x, kick_move_z; /* the part of this frame's move that came from it */
static f32 hurt_dir = 1.0f; /* which way the view rolls after a hit: toward the side it came from */
static u32 hurt_roll_seed = 12345u;

/* Applies damage in survival only. Creative and adventure ignore it. As in Minecraft, a hit starts 20 ticks of protection: for the first 10 only a bigger hit counts, and only by the difference. */
int hurt_player_raw(f32 amount)
{
	int kind = damage_kind;
	f32 full;
	damage_kind = DMG_GENERIC;
	if (!survival_active || amount <= 0.0f || health <= 0.0f) return 0;
	amount = ench_protect(amount, kind);
	if (amount <= 0.0f) return 0;
	full = amount;
	if (hurt_invuln > 10.0f) {
		if (amount <= hurt_last) return 0;
		amount -= hurt_last;
		hurt_last = full;
	}
	wake_up(1, 0); /* a blow throws the sleeper out of bed */
	stat_add(STAT_TAKEN, (u32)(amount * 10.0f + 0.5f));
	if (absorption > 0.0f) {
		f32 taken = fminf(absorption, amount);
		absorption -= taken;
		amount -= taken;
	}
	if (hurt_invuln > 10.0f) {
		health -= amount;
		sound_play_player_hurt();
	} else {
		hurt_last = full;
		hurt_invuln = 20.0f;
		health -= amount;
		sound_play_player_hurt();
		hurt_roll_seed = hurt_roll_seed * 1664525u + 1013904223u;
		hurt_dir = (hurt_roll_seed >> 24) & 1u ? 1.0f : -1.0f; /* a hit with no attacker rolls either way */
		hurt_front = 0.0f;
	}
	if (health < 0.0f) health = 0.0f;
	sleeping = 0;
	sleep_ticks = 0.0f;
	return 1;
}

int hurt_player(f32 amount)
{
	if (!survival_active || amount <= 0.0f) return 0;
	/* EntityPlayer.damageEntity: a raised sword takes (1 + damage) / 2 of anything armor could also stop */
	if (blocking) amount = (1.0f + amount) * 0.5f;
	if (effect_amp(FX_RESIST) >= 0) amount *= (f32)(25 - 5 * (effects[FX_RESIST].amp + 1)) / 25.0f;
	if (!hurt_player_raw(armor_absorb(amount))) return 0;
	exhaustion += 0.3f; /* DamageSource.hungerDamage of the blows armour can stop */
	return 1;
}

/* hurtCameraEffect: sin(t^4 * pi) of the ten ticks after a hit, up to 14 degrees. */
static f32 hurt_angle(void)
{
	f32 t = (hurt_invuln - 10.0f) / 10.0f;
	if (t <= 0.0f || !survival_active) return 0.0f;
	if (t > 1.0f) t = 1.0f;
	t *= t;
	t *= t;
	return sinf(t * 3.14159265f) * 0.2443461f;
}

/* A blow from the side rolls the view, one from ahead or behind tips it. The dead also lean: 40 - 8000 / (ticks + 200) degrees over their twenty ticks. */
f32 player_hurt_roll(void)
{
	f32 roll = hurt_angle() * hurt_dir;
	if (survival_active && health <= 0.0f) roll += (40.0f - 8000.0f / (death_ticks + 200.0f)) * (PI / 180.0f);
	return roll;
}

f32 player_hurt_tilt(void)
{
	return hurt_angle() * hurt_front;
}

void player_hurt_tick(f32 ticks)
{
	death_ticks = survival_active && health <= 0.0f ? fminf(death_ticks + ticks, 20.0f) : 0.0f;
	hurt_invuln -= ticks;
	if (hurt_invuln < 0.0f) hurt_invuln = 0.0f;
}

/* EntityLivingBase.knockBack: half the old motion, plus 0.4 away from (from_x, from_z) and 0.4 up. */
static int sprinting;
static f32 h_vel_x, h_vel_z; /* horizontal velocity in blocks per game tick */

void player_knockback(f32 from_x, f32 from_z)
{
	f32 dx = from_x - player_x, dz = from_z - player_z, len = sqrtf(dx * dx + dz * dz);
	if (!survival_active || spectator_mode || player_flying) return;
	if (len < 0.001f) {
		dx = 1.0f;
		dz = 0.0f;
		len = 1.0f;
	}
	hurt_dir = (-dx * cosf(yaw) + dz * sinf(yaw)) / len; /* the share of the blow that came from the right */
	hurt_front = (dx * sinf(yaw) + dz * cosf(yaw)) / len;
	h_vel_x *= 0.5f; /* knockBack halves all the old motion, the walk included */
	h_vel_z *= 0.5f;
	kick_x = kick_x * 0.5f - dx / len * 0.4f;
	kick_z = kick_z * 0.5f - dz / len * 0.4f;
	velocity_y = velocity_y * 0.5f + 0.4f;
	if (velocity_y > 0.4f) velocity_y = 0.4f;
	on_ground = 0;
}

/* Entity.addVelocity on the player. Horizontal motion fades like a knockback slide. */
void player_push(f32 vx, f32 vy, f32 vz)
{
	if (!survival_active || spectator_mode || player_flying) return;
	kick_x += vx;
	kick_z += vz;
	velocity_y += vy;
	if (vy > 0.0f) on_ground = 0;
}

/* A player put down somewhere new carries nothing over: no motion, no fire, no fall. */
void player_arrive(void)
{
	h_vel_x = h_vel_z = 0.0f;
	kick_x = kick_z = 0.0f;
	velocity_y = 0.0f;
	on_ground = 1;
	fall_peak = player_y;
	sprinting = 0;
	break_progress = 0.0f;
	break_total = 0.0f;
}

void player_reset_motion(void)
{
	boats_leave();
	carts_leave();
	mobs_leave();
	player_arrive();
	player_burn_ticks = 0.0f;
}

int player_can_crit(void)
{
	const f32 feet = player_y - PLAYER_EYE_HEIGHT;
	const int x = floor_to_int(player_x), z = floor_to_int(player_z);
	return !on_ground && !is_climbable(block_at(x, floor_to_int(feet + 0.9f), z)) && !is_fluid(block_at(x, floor_to_int(feet + 0.4f), z));
}

int player_sprinting(void)
{
	return sprinting;
}

/* After a sprinting blow: sprinting ends and the player's own motion drops to 0.6. */
void player_stop_sprint(void)
{
	sprinting = 0;
	h_vel_x *= 0.6f;
	h_vel_z *= 0.6f;
}

/* EntityPlayer.attackEntityFrom: what a mob, its shot or a blast does by difficulty: nothing on peaceful, half and one more on easy, half again on hard. */
/* Ticks the player stays alight: 160 when fire or lava sets it, counted down, and put out by water. */
f32 player_burn_ticks;

f32 difficulty_scaled_damage(f32 amount)
{
	if (world_settings.difficulty == DIFFICULTY_PEACEFUL) return 0.0f;
	if (world_settings.difficulty == DIFFICULTY_EASY) return amount * 0.5f + 1.0f;
	if (world_settings.difficulty == DIFFICULTY_HARD) return amount * 1.5f;
	return amount;
}

static u32 last_jump_frame, last_forward_tap_frame;

int player_sneaking(void)
{
	return sneaking;
}

int player_in_block(void)
{
	int b = block_at(floor_to_int(player_x), floor_to_int(player_y), floor_to_int(player_z));
	return !spectator_mode && is_opaque(b) && !is_model(b) && !is_leaf_block(b);
}

static int touches_cactus(f32 feet)
{
	f32 hw = PLAYER_RADIUS + 0.02f;
	int x, y, z;
	for (x = floor_to_int(player_x - hw); x <= floor_to_int(player_x + hw); ++x)
		for (y = floor_to_int(feet - 0.02f); y <= floor_to_int(feet + PLAYER_HEIGHT); ++y)
			for (z = floor_to_int(player_z - hw); z <= floor_to_int(player_z + hw); ++z)
				if (block_at(x, y, z) == BLOCK_CACTUS) return 1;
	return 0;
}

/* Entity.moveEntity while sneaking: the step shrinks until there is still ground within a block below. */
static void keep_to_the_edge(f32 *dx, f32 *dz, f32 feet)
{
#define SHRINK(v) (fabsf(v) <= 0.05f ? 0.0f : (v) > 0.0f ? (v) - 0.05f : (v) + 0.05f)
	while (*dx != 0.0f && !collides_at(player_x + *dx, feet - 1.0f, player_z)) *dx = SHRINK(*dx);
	while (*dz != 0.0f && !collides_at(player_x, feet - 1.0f, player_z + *dz)) *dz = SHRINK(*dz);
	while (*dx != 0.0f && *dz != 0.0f && !collides_at(player_x + *dx, feet - 1.0f, player_z + *dz)) {
		*dx = SHRINK(*dx);
		*dz = SHRINK(*dz);
	}
#undef SHRINK
}
static int forward_was_held, sprinting;
static f32 h_vel_x, h_vel_z; /* horizontal velocity in blocks per game tick */

/* Widens the view while sprinting and eases back after, then rebuilds the projection. */
void update_view_fov(void)
{
	f32 target = PROJECTION_FOV + ((sprinting && option_on[OPT_SPRINT_FOV]) ? FOV_SPRINT_BOOST : 0.0f);
	f32 step = 1.0f - powf(1.0f - FOV_SMOOTH_PER_TICK, simulation_ticks_per_frame);
	view_fov += (target - view_fov) * step;
	guPerspective(projection_matrix, view_fov, display_aspect, PROJECTION_NEAR, PROJECTION_FAR);
}

/* 1.7.10 walk bob. Amplitude follows ground speed, eases per tick, and is zero in the air or while flying.
 * Off means every offset stays zero. */
static void update_view_bob(f32 moved)
{
	static f32 bob_distance, bob_amount;
	f32 target = 0.0f, phase, sway, tilt_cos;
	if (!option_on[OPT_VIEW_BOBBING]) {
		view_bob_side = 0.0f;
		view_bob_dip = 0.0f;
		view_bob_roll = 0.0f;
		view_bob_tilt = 0.0f;
		return;
	}
	bob_distance = fmodf(bob_distance + moved * VIEW_BOB_DISTANCE_PER_BLOCK, 2.0f);
	if (on_ground && !player_flying && !spectator_mode) {
		target = moved / simulation_ticks_per_frame;
		if (target > VIEW_BOB_WALK_CAP) target = VIEW_BOB_WALK_CAP;
	}
	bob_amount += (target - bob_amount) * (1.0f - powf(1.0f - VIEW_BOB_EASE, simulation_ticks_per_frame));
	phase = -bob_distance * PI;
	sway = sinf(phase) * bob_amount;
	view_bob_side = sway * VIEW_BOB_SWAY;
	view_bob_dip = -cosf(phase) * cosf(phase) * bob_amount;
	view_bob_roll = sway * VIEW_BOB_ROLL_DEG * (PI / 180.0f);
	tilt_cos = cosf(phase - VIEW_BOB_TILT_PHASE);
	view_bob_tilt = tilt_cos * tilt_cos * bob_amount * VIEW_BOB_TILT_DEG * (PI / 180.0f);
}

/* Returns the fluid that any part of the player's body box touches, lava first, or -1 for none. Minecraft tests the whole body box. */
static int body_fluid(f32 feet)
{
	int bx = floor_to_int(player_x), bz = floor_to_int(player_z), y, top = floor_to_int(feet + PLAYER_HEIGHT - 0.001f), found = -1;
	for (y = floor_to_int(feet + 0.001f); y <= top; ++y) {
		int block = block_at(bx, y, bz);
		if (!is_fluid(block)) continue;
		if (fluid_kind(block) == FLUID_LAVA) return FLUID_LAVA;
		found = FLUID_WATER;
	}
	return found;
}

/* Vertical sink drag. Lava drags harder than water. */
static f32 swim_drag_for(int fluid)
{
	return fluid == FLUID_LAVA ? LAVA_DRAG : SWIM_DRAG;
}

/* Forward momentum drag in water and lava. */
static f32 swim_h_drag_for(int fluid)
{
	return fluid == FLUID_LAVA ? LAVA_H_DRAG : SWIM_H_DRAG;
}

/* Game ticks until the next lava hit while the body stays in lava. Survival only, see hurt_player. */
static f32 lava_hurt_timer;

/* Blocks walked on the ground between footsteps. */
/* Minecraft plays a step every 1 / 0.6 blocks walked on the ground. */
#define STEP_DISTANCE (1.0f / 0.6f)
static f32 step_distance;

/* Whether the body was in water last frame, and blocks swum since the last stroke sound. */
static int in_water;
static f32 swim_distance;

/* Block under the feet: the cell the feet are in, or the cell below if that is air. */
static int block_underfoot(void)
{
	int x = floor_to_int(player_x), z = floor_to_int(player_z);
	int y = floor_to_int(player_y - PLAYER_EYE_HEIGHT);
	int block = block_at(x, y, z);
	if (block == BLOCK_AIR) block = block_at(x, y - 1, z);
	return block;
}

/* Entity.isEntityInsideOpaqueBlock: eight points around the eyes, 0.8 of the body wide and a tenth of a block tall. */
static int player_head_in_block(void)
{
	int i;
	for (i = 0; i < 8; ++i) {
		f32 x = player_x + ((f32)(i & 1) - 0.5f) * 0.48f;
		f32 y = player_y + ((f32)((i >> 1) & 1) - 0.5f) * 0.1f;
		f32 z = player_z + ((f32)((i >> 2) & 1) - 0.5f) * 0.48f;
		if (block_suffocates(block_at(floor_to_int(x), floor_to_int(y), floor_to_int(z)))) return 1;
	}
	return 0;
}

/* The sneak button held, or switched on with the Toggle setting. */
static int sneak_wanted(const InputState *in)
{
	return sneak_toggle ? sneak_latched : (in->held & IN_CLIMB_DOWN) != 0;
}

void update_player(const InputState *in)
{
	f32 forward = in->forward, strafe = in->strafe, dx, dz, feet, next_y, climb = 0.0f, speed_scale = 1.0f;
	f32 old_x = player_x, old_z = player_z, moved, support, next_top;
	int grounded, climbing, climb_wall, swimming, fluid, was_ground = on_ground, flight_toggled = 0, ground_walk;
	if (sleeping) return; /* the bed holds the body still */
	yaw += in->yaw_rate * LOOK_RADIANS_PER_TICK * (f32)look_speed[0] * 0.01f * simulation_ticks_per_frame;
	pitch += in->pitch_rate * LOOK_RADIANS_PER_TICK * (f32)look_speed[1] * 0.01f * simulation_ticks_per_frame;
	yaw = fmodf(yaw, 2.0f * PI);
	if (pitch > PITCH_LIMIT) pitch = PITCH_LIMIT;
	if (pitch < -PITCH_LIMIT) pitch = -PITCH_LIMIT;
	feet = player_y - PLAYER_EYE_HEIGHT;
	support = highest_surface_below(player_x, feet, player_z);
	grounded = collides_at(player_x, feet - 0.04f, player_z) || (support >= 0.0f && feet - support <= 0.04f);
	/* Spectator always flies. Set it before the swim and climb checks read player_flying. */
	if (world_settings.game_mode != GAME_MODE_CREATIVE) player_flying = 0;
	if (spectator_mode) player_flying = 1;
	/* Climbing uses the body cell, not the feet cell, so the player can stand on the floor beside a ladder. */
	climb_wall = against_wall(floor_to_int(player_x), floor_to_int(feet + 0.9f), floor_to_int(player_z));
	/* a vine that hangs free holds the body too, but there is nothing to climb up along (EntityLivingBase.isOnLadder) */
	climbing = !player_flying && (climb_wall || (!grounded && is_climbable(block_at(floor_to_int(player_x), floor_to_int(feet + 0.9f), floor_to_int(player_z)))));
	if (climbing) {
		if (climb_wall && ((in->held & IN_JUMP) || forward > 0.3f)) climb = CLIMB_SPEED;
		else if (forward < -0.3f) climb = -CLIMB_IDLE_SPEED; /* 1.7.10 slides down a ladder at 0.15 */
		else climb = sneak_wanted(in) ? 0.0f : -CLIMB_IDLE_SPEED; /* sneaking hangs on */
	}
	/* Water and lava slow the body, let it swim, and block the ground jump, as in Minecraft. Flying does not swim. */
	fluid = body_fluid(feet);
	swimming = !player_flying && !climbing && fluid >= 0;
	/* Lava hits survival players every LAVA_HURT_TICKS while the body is in it. Leaving lava resets the timer. */
	if (swimming && fluid == FLUID_LAVA) {
		if (lava_hurt_timer <= 0.0f) {
			if (effect_amp(FX_FIRE_RES) < 0) { damage_kind = DMG_FIRE; hurt_player(LAVA_DAMAGE); }
			lava_hurt_timer = LAVA_HURT_TICKS;
		}
		lava_hurt_timer -= simulation_ticks_per_frame;
	} else {
		lava_hurt_timer = 0.0f;
	}
	/* EntityLivingBase.onEntityUpdate: a head inside a full block costs a point, and the ten ticks of hurt immunity pace it. Armour does not help. */
	{
		static f32 wall_hurt_timer;
		if (!spectator_mode && player_head_in_block()) {
			wall_hurt_timer -= simulation_ticks_per_frame;
			if (wall_hurt_timer <= 0.0f) {
				damage_kind = DMG_GENERIC;
				hurt_player_raw(1.0f);
				wall_hurt_timer = 10.0f;
			}
		} else {
			wall_hurt_timer = 0.0f;
		}
	}
	/* Entity.onEntityUpdate: standing in fire costs a point a second and sets the player alight, lava sets it alight too, and every second alight costs a point until eight seconds pass or water puts it out. */
	{
		static f32 fire_hurt_timer;
		int fx = floor_to_int(player_x), fy = floor_to_int(player_y - PLAYER_EYE_HEIGHT), fz = floor_to_int(player_z);
		f32 before = player_burn_ticks;
		if (block_at(fx, fy, fz) == BLOCK_FIRE || block_at(fx, fy + 1, fz) == BLOCK_FIRE) {
			player_burn_ticks = burn_time(160.0f);
			fire_hurt_timer -= simulation_ticks_per_frame;
			if (fire_hurt_timer <= 0.0f) {
				if (effect_amp(FX_FIRE_RES) < 0) { damage_kind = DMG_FIRE; hurt_player(1.0f); }
				fire_hurt_timer = 20.0f;
			}
		} else {
			fire_hurt_timer = 0.0f;
		}
		if (swimming && fluid == FLUID_LAVA) player_burn_ticks = burn_time(300.0f); /* setFire(15) */
		else if ((swimming && fluid == FLUID_WATER) || (player_burn_ticks > 0.0f && weather_rains_on(floor_to_int(player_x), floor_to_int(player_y), floor_to_int(player_z)))) {
			if (player_burn_ticks > 0.0f) sound_play_doused_at(player_x, player_y, player_z);
			player_burn_ticks = 0.0f;
		}
		if (player_burn_ticks > 0.0f) {
			player_burn_ticks -= simulation_ticks_per_frame;
			if (player_burn_ticks < 0.0f) player_burn_ticks = 0.0f;
			if (floorf(before / 20.0f) != floorf(player_burn_ticks / 20.0f) && before < 160.0f && effect_amp(FX_FIRE_RES) < 0) { damage_kind = DMG_FIRE; hurt_player_raw(1.0f); }
		}
	}
	/* blocks that do not exist yet read as air: hold still instead of falling through them */
	if (!player_flying && !ground_ready(player_x, player_z, 0.0f)) {
		velocity_y = 0.0f;
		h_vel_x = h_vel_z = kick_x = kick_z = 0.0f;
		fall_peak = player_y;
		return;
	}
	/* On a boat, a pig or a horse the body does not move itself: the mount carries it. Sneaking steps off. */
	if (boats_riding() || mobs_riding() || carts_riding()) {
		mobs_ride_input(in->forward, in->strafe, (in->held & IN_JUMP) != 0);
		if (in->pressed & IN_CLIMB_DOWN) {
			boats_dismount();
			carts_dismount();
			mobs_dismount();
		}
		if (in->pressed & (IN_CYCLE | IN_CYCLE_BACK)) {
			hotbar_selection = (hotbar_selection + (in->pressed & IN_CYCLE_BACK ? HOTBAR_SLOTS - 1 : 1)) % HOTBAR_SLOTS;
			selected_block = hand_block();
		}
		velocity_y = 0.0f;
		h_vel_x = h_vel_z = kick_x = kick_z = 0.0f;
		on_ground = 1;
		fall_peak = player_y;
		sprinting = 0;
		sneaking = 0;
		sneak_latched = 0;
		view_sneak_dip = 0.0f;
		update_view_bob(0.0f);
		return;
	}
	/* Track the highest point since leaving the ground for fall damage. Water and lava reset it, so swimming never hurts. */
	if (on_ground || velocity_y > 0.0f || player_flying || swimming || climbing) fall_peak = player_y;
	/* Creative: two jump presses in quick succession toggle flight, as in Minecraft. Spectator cannot toggle. */
	if (in->pressed & IN_JUMP) {
		if (world_settings.game_mode == GAME_MODE_CREATIVE && !spectator_mode && video_frames - last_jump_frame <= DOUBLE_TAP_FRAMES) {
			player_flying = !player_flying;
			velocity_y = 0.0f;
			h_vel_x = h_vel_z = 0.0f;
			flight_toggled = 1;
		}
		last_jump_frame = video_frames;
	}
	if (grounded && !climbing && !swimming && !player_flying && !flight_toggled && (in->pressed & IN_JUMP)) {
		stat_add(STAT_JUMP, 1);
		velocity_y = JUMP_IMPULSE + (effect_amp(FX_JUMP) >= 0 ? 0.1f * (f32)(effects[FX_JUMP].amp + 1) : 0.0f);
		grounded = 0;
		if (sprinting) {
			h_vel_x += sinf(yaw) * SPRINT_JUMP_BOOST;
			h_vel_z += cosf(yaw) * SPRINT_JUMP_BOOST;
		}
		if (survival_active) exhaustion += sprinting ? 0.8f : EXHAUSTION_PER_JUMP;
	}
	if (in->pressed & (IN_CYCLE | IN_CYCLE_BACK)) {
		hotbar_selection = (hotbar_selection + (in->pressed & IN_CYCLE_BACK ? HOTBAR_SLOTS - 1 : 1)) % HOTBAR_SLOTS;
		selected_block = hand_block();
	}
	/* EntityPlayerSP.onLivingUpdate: while an item is in use (blocking, eating, drawing the bow) movement is a fifth */
	if (blocking || eating_ticks() > 0.0f || bow_charge() > 0.0f) {
		sprinting = 0;
		last_forward_tap_frame = 0;
	}
	/* In flight the button descends and is always held, so taking off ends a switched-on sneak. */
	if (player_flying || spectator_mode) sneak_latched = 0;
	else if (sneak_toggle && !swimming && (in->pressed & IN_CLIMB_DOWN)) sneak_latched = !sneak_latched;
	sneaking = sneak_wanted(in) && !player_flying && !spectator_mode && !swimming;
	view_sneak_dip += ((sneaking && !climbing ? 0.08f : 0.0f) - view_sneak_dip) * 0.3f;
	/* Double-tapping forward starts a sprint that lasts while forward is held. */
	if (forward > 0.5f && !forward_was_held) {
		if (video_frames - last_forward_tap_frame <= DOUBLE_TAP_FRAMES) sprinting = 1;
		last_forward_tap_frame = video_frames;
	}
	forward_was_held = forward > 0.5f;
	if (!forward_was_held || (survival_active && food <= 6.0f)) sprinting = 0; /* a hungry player cannot sprint */
	if (sneaking) sprinting = 0;
	if (player_flying) speed_scale = FLY_MULTIPLIER * (sprinting ? FLY_SPRINT_MULTIPLIER : 1.0f);
	else if (sprinting) speed_scale = SPRINT_MULTIPLIER;
	speed_scale *= effect_speed_scale();
	if (blocking || eating_ticks() > 0.0f || bow_charge() > 0.0f) speed_scale *= 0.2f;
	if (sneaking && !climbing) speed_scale *= 0.3f;
	if (!player_flying && (block_at(floor_to_int(player_x), floor_to_int(feet + 0.2f), floor_to_int(player_z)) == BLOCK_COBWEB || block_at(floor_to_int(player_x), floor_to_int(feet + 1.2f), floor_to_int(player_z)) == BLOCK_COBWEB)) {
		speed_scale *= 0.25f;
		if (velocity_y < -0.02f) velocity_y = -0.02f;
		fall_peak = player_y;
	}
	ground_walk = grounded && !swimming && !climbing && !player_flying;
	if (player_flying || (grounded && !swimming) || climbing) {
		dx = (sinf(yaw) * forward + cosf(yaw) * strafe) * MOVE_SPEED * speed_scale;
		dz = (cosf(yaw) * forward - sinf(yaw) * strafe) * MOVE_SPEED * speed_scale;
	} else {
		/* Airborne and swimming input only nudges the momentum, and drag slows it, as in Minecraft. */
		f32 input_len = sqrtf(forward * forward + strafe * strafe);
		f32 accel = (swimming ? SWIM_ACCEL : AIR_ACCEL) * simulation_ticks_per_frame;
		f32 drag = powf(swimming ? swim_h_drag_for(fluid) : AIR_DRAG, simulation_ticks_per_frame);
		if (input_len > 1.0f) accel /= input_len;
		if (swimming && fluid == FLUID_WATER) {
			f32 run[3];
			if (water_current(floor_to_int(player_x), floor_to_int(feet + 0.4f), floor_to_int(player_z), run)) {
				h_vel_x += run[0] * WATER_PUSH * simulation_ticks_per_frame;
				h_vel_z += run[2] * WATER_PUSH * simulation_ticks_per_frame;
				velocity_y += run[1] * WATER_PUSH * simulation_ticks_per_frame;
			}
		}
		h_vel_x = (h_vel_x + (sinf(yaw) * forward + cosf(yaw) * strafe) * accel) * drag;
		h_vel_z = (h_vel_z + (cosf(yaw) * forward - sinf(yaw) * strafe) * accel) * drag;
		dx = h_vel_x * simulation_ticks_per_frame;
		dz = h_vel_z * simulation_ticks_per_frame;
	}
	if (ground_walk) {
		int under = block_at(floor_to_int(player_x), floor_to_int(feet - 0.1f), floor_to_int(player_z));
		if (under == BLOCK_ICE || under == BLOCK_PACKED_ICE) {
			/* slipperiness 0.98: the walk builds and fades instead of following the stick at once */
			f32 keep = powf(0.8918f, simulation_ticks_per_frame);
			h_vel_x = h_vel_x * keep + dx / simulation_ticks_per_frame * (1.0f - keep);
			h_vel_z = h_vel_z * keep + dz / simulation_ticks_per_frame * (1.0f - keep);
			dx = h_vel_x * simulation_ticks_per_frame;
			dz = h_vel_z * simulation_ticks_per_frame;
		} else if (under == BLOCK_SOUL_SAND) {
			dx *= 0.55f;
			dz *= 0.55f;
		}
	}
	kick_move_x = kick_move_z = 0.0f;
	if (kick_x != 0.0f || kick_z != 0.0f) {
		f32 keep = powf(grounded ? 0.546f : 0.91f, simulation_ticks_per_frame);
		kick_move_x = kick_x;
		kick_move_z = kick_z;
		dx += kick_x * simulation_ticks_per_frame;
		dz += kick_z * simulation_ticks_per_frame;
		kick_x *= keep;
		kick_z *= keep;
		if (fabsf(kick_x) + fabsf(kick_z) < 0.005f) kick_x = kick_z = 0.0f;
	}
	if (ground_walk && sneaking) keep_to_the_edge(&dx, &dz, feet);
	if (spectator_mode || !collides_at(player_x + dx, feet, player_z)) player_x += dx;
	else if (ground_walk && (next_top = step_up_surface(player_x + dx, feet, player_z)) >= 0.0f) {
		player_x += dx;
		feet = next_top;
		player_y = feet + PLAYER_EYE_HEIGHT;
		velocity_y = 0.0f;
	}
	if (spectator_mode || !collides_at(player_x, feet, player_z + dz)) player_z += dz;
	else if (ground_walk && (next_top = step_up_surface(player_x, feet, player_z + dz)) >= 0.0f) {
		player_z += dz;
		feet = next_top;
		player_y = feet + PLAYER_EYE_HEIGHT;
		velocity_y = 0.0f;
	}
	/* Blocked axes end up with zero velocity, so the next airborne frame starts from rest on that axis. */
	/* the walking velocity is what was walked, not what a knockback carried: it is a separate slide, and counting it twice flung the player */
	h_vel_x = (player_x - old_x) / simulation_ticks_per_frame - kick_move_x;
	h_vel_z = (player_z - old_z) / simulation_ticks_per_frame - kick_move_z;
	if (player_flying) {
		/* Hold jump to rise, hold climb down to descend, otherwise hover. */
		velocity_y = 0.0f;
		if (in->held & IN_JUMP) velocity_y += FLY_SPEED;
		if (in->held & IN_CLIMB_DOWN) velocity_y -= FLY_SPEED;
	} else if (climbing) {
		velocity_y = climb;
	} else if (swimming) {
		/* Holding jump swims up. Otherwise the body sinks slowly, as in Minecraft. */
		if (in->held & IN_JUMP) velocity_y += SWIM_UP_ACCEL * simulation_ticks_per_frame;
		velocity_y = (velocity_y - SWIM_GRAVITY * simulation_ticks_per_frame) * powf(swim_drag_for(fluid), simulation_ticks_per_frame);
	} else {
		velocity_y = (velocity_y - 0.08f * simulation_ticks_per_frame) * powf(0.98f, simulation_ticks_per_frame);
	}
	next_y = player_y + velocity_y * simulation_ticks_per_frame;
	/* Falling feet that cross a support top land on it, which covers snow layers and lily pads. */
	support = velocity_y <= 0.0f ? highest_surface_below(player_x, feet, player_z) : -1.0f;
	if (spectator_mode || (!collides_at(player_x, next_y - PLAYER_EYE_HEIGHT, player_z) && !(support >= 0.0f && next_y - PLAYER_EYE_HEIGHT < support))) {
		player_y = next_y;
		on_ground = 0;
	} else if (velocity_y <= 0.0f) {
		if (support >= 0.0f) player_y = support + PLAYER_EYE_HEIGHT;
		velocity_y = 0.0f;
		on_ground = 1;
	} else {
		f32 ceiling = lowest_ceiling_above(player_x, feet + PLAYER_HEIGHT, player_z);
		if (ceiling <= CHUNK_HEIGHT) player_y = ceiling - PLAYER_HEIGHT + PLAYER_EYE_HEIGHT;
		velocity_y = 0.0f;
		on_ground = 0;
	}
	moved = sqrtf((player_x - old_x) * (player_x - old_x) + (player_z - old_z) * (player_z - old_z));
	update_view_bob(moved);
	/* Footsteps play every STEP_DISTANCE blocks walked on the ground. Leaving the ground restarts the count. */
	if (ground_walk && !sneaking) {
		step_distance += moved;
		if (step_distance >= STEP_DISTANCE) {
			step_distance = 0.0f;
			sound_play_step(block_underfoot());
			redstone_ore_touched(floor_to_int(player_x), floor_to_int(player_y - PLAYER_EYE_HEIGHT - 0.2f), floor_to_int(player_z));
		}
	} else if (climbing && velocity_y != 0.0f) {
		step_distance += fabsf(velocity_y) * simulation_ticks_per_frame;
		if (step_distance >= STEP_DISTANCE) {
			step_distance = 0.0f;
			sound_play_step(BLOCK_LADDER);
		}
	} else {
		step_distance = 0.0f;
	}
	/* Entering water plays a splash. Moving in water plays a stroke every STEP_DISTANCE blocks. Lava makes no sound here. */
	if (swimming && fluid == FLUID_WATER) {
		if (!in_water) {
			sound_play_splash();
			spawn_water_entry(player_x, floorf(player_y - PLAYER_EYE_HEIGHT) + 0.0f, player_z, 0.6f, 0.0f, 0.0f, 0.0f);
		}
		in_water = 1;
		swim_distance += moved;
		if (swim_distance >= STEP_DISTANCE) {
			swim_distance = 0.0f;
			sound_play_swim();
		}
	} else {
		in_water = 0;
		swim_distance = 0.0f;
	}
	/* EntityPlayer.addMovementStat: walking 0.01 a block, sprinting 0.1, swimming 0.015 */
	if (survival_active) {
		if (swimming) exhaustion += moved * 0.015f;
		else if (on_ground && !climbing) exhaustion += moved * (sprinting ? 0.1f : EXHAUSTION_PER_BLOCK);
	}
	if (on_ground && !was_ground && survival_active) {
		f32 fall = fall_peak - player_y;
		farm_trample(floor_to_int(player_x), floor_to_int(player_y - PLAYER_EYE_HEIGHT - 0.2f), floor_to_int(player_z), fall);
		f32 fall_cost = ceilf(fall - 0.01f - FALL_SAFE_DISTANCE - (effect_amp(FX_JUMP) >= 0 ? (f32)(effects[FX_JUMP].amp + 1) : 0.0f));
		if (fall_cost > 0.0f) {
			sound_play_fall((int)ceilf(fall_cost) > 4, -1, 0.0f, 0.0f, 0.0f);
			sound_play_step(block_underfoot()); /* and the ground it was taken on */
			damage_kind = DMG_FALL;
			hurt_player_raw(fall_cost);
		}
	}
	if (on_ground && !was_ground) spawn_landing_particles(floor_to_int(player_x), floor_to_int(player_y - PLAYER_EYE_HEIGHT - 0.2f), floor_to_int(player_z), fall_peak - player_y);
	if (sprinting && !swimming && simulation_ticks_per_frame > 0.0f) {
		/* Entity.onEntityUpdate: a chip of the ground a tick, thrown back from a runner's feet */
		static f32 chips;
		chips = fminf(chips + simulation_ticks_per_frame, 2.0f);
		for (; chips >= 1.0f; chips -= 1.0f)
			spawn_foot_particle(player_x, player_y - PLAYER_EYE_HEIGHT, player_z, PLAYER_RADIUS * 2.0f, dx / simulation_ticks_per_frame * -4.0f, 1.5f, dz / simulation_ticks_per_frame * -4.0f);
	}
	if (survival_active) {
		/* a cactus pricks through armour's share; a head inside a block chokes a point every ten ticks */
		if (hurt_invuln <= 10.0f && touches_cactus(player_y - PLAYER_EYE_HEIGHT)) hurt_player(1.0f);
		if (player_in_block()) hurt_player_raw(1.0f);
	}
	/* Falling out of the world kills; a creative player is just put back. */
	if (player_y < (in_end() ? -64.0f : -8.0f)) {
		if (survival_active) health = 0.0f;
		else respawn_player();
	}
}

/* Lifts the player out of any block it entered while spectating. */
void unstick_player(void)
{
	while (player_y < CHUNK_HEIGHT && collides_at(player_x, player_y - PLAYER_EYE_HEIGHT, player_z)) player_y += 0.5f;
}

/* Spectator flight ignores collision and interaction. Leaving it returns the player to normal falling. */
void set_spectator_mode(int on)
{
	spectator_mode = on;
	player_flying = on;
	velocity_y = 0.0f;
	if (!on) unstick_player();
}

/* Puts the player on the column at x, z once its chunks are in, so the first frame starts on ground. */
void place_player(f32 x, f32 z)
{
	player_x = x;
	player_z = z;
	load_chunk_window();
	load_world_near(SPAWN_LOAD_DISTANCE_SQ);
	player_y = surface_height_at(floor_to_int(x), floor_to_int(z)) + PLAYER_EYE_HEIGHT;
	velocity_y = 0.0f;
}
