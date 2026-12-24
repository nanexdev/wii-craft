#include "books.h"
#include "progress.h"
#include "trade.h"
#include "relics.h"
#include "carts.h"
#include "structures.h"
#include "village.h"
#include "redstone.h"
#include "lighting.h"
#include <math.h>
#include "achievements.h"
#include "blockticks.h"
#include "weather.h"
#include "boats.h"
#include "devices.h"
#include "signs.h"
#include "spawn.h"
#include "fishing.h"
#include "survival.h"
#include "names.h"
#include "enchant.h"
#include "chest.h"
#include "arrows.h"
#include "blast.h"
#include "projectiles.h"
#include "blocks.h"
#include "gameplay.h"
#include "container.h"
#include "blockdata.h"
#include "effects.h"
#include "gui.h"
#include "items.h"
#include "creative.h"
#include "menu.h"
#include "mobs.h"
#include "state.h"
#include "world.h"
#include "sound.h"
#include "particles.h"
#include "render.h"

#define MINE_SOUND_INTERVAL 0.2f /* seconds between mining hits, as Minecraft plays them every 4 ticks */

/* Seconds until the next mining hit sound. Zero means the next hit plays at once. */
static f32 mine_sound_timer;

/* Survival mining: hold the destroy button on one block until its break time has passed. */
void survival_mine(u32 held, f32 seconds)
{
	int block;
	if (!(held & IN_DESTROY)) {
		break_progress = 0.0f;
		mine_sound_timer = 0.0f;
		return;
	}
	block = block_at(target_x, target_y, target_z);
	if (block_hardness(block) < 0.0f) {
		break_progress = 0.0f;
		mine_sound_timer = 0.0f;
		return;
	}
	if (break_x != target_x || break_y != target_y || break_z != target_z) {
		break_x = target_x;
		break_y = target_y;
		break_z = target_z;
		break_progress = 0.0f;
		mine_sound_timer = 0.0f;
	}
	if (mine_sound_timer <= 0.0f) {
		sound_play_hit(block);
		mine_sound_timer = MINE_SOUND_INTERVAL;
	}
	mine_sound_timer -= seconds;
	{
		/* a chip a tick off the face that is hit */
		static f32 chips;
		chips = fminf(chips + seconds * 20.0f, 2.0f);
		for (; chips >= 1.0f; chips -= 1.0f) {
			f32 box[6];
			int face = place_y > target_y ? 0 : place_y < target_y ? 1 : place_z > target_z ? 2 : place_z < target_z ? 3 : place_x < target_x ? 4 : 5;
			target_extent(box);
			spawn_hit_particle(block, target_x, target_y, target_z, face, box);
		}
	}
	break_total = block_break_seconds(block);
	break_progress += seconds;
	if (break_progress >= break_total) {
		break_progress = 0.0f;
		break_target_block();
	}
}

const ButtonMap wpad_map[] = {
	{ WPAD_BUTTON_UP, IN_UP }, { WPAD_BUTTON_DOWN, IN_DOWN }, { WPAD_BUTTON_LEFT, IN_LEFT }, { WPAD_BUTTON_RIGHT, IN_RIGHT },
	{ WPAD_BUTTON_A, IN_SELECT | IN_DESTROY }, { WPAD_BUTTON_B, IN_BACK | IN_PLACE }, { WPAD_BUTTON_1, IN_CYCLE },
	{ WPAD_BUTTON_2, IN_JUMP }, { WPAD_NUNCHUK_BUTTON_C, IN_JUMP }, { WPAD_NUNCHUK_BUTTON_Z, IN_CLIMB_DOWN },
	{ WPAD_BUTTON_PLUS, IN_DEBUG | IN_DROP }, { WPAD_BUTTON_MINUS, IN_SAVE | IN_INVENTORY }, { WPAD_BUTTON_HOME, IN_PAUSE }
};

/* GameCube layout: A selects and jumps, B goes back in a screen and sneaks in play (climbs and flies down), Y opens the inventory, X takes the next hotbar item, Z quick moves in a screen, Start pauses and, held in a screen, drops the stack.
 * read_input adds the rest: B's sneak, the d-pad along the hotbar in play, the C-stick to look around, Start held in a screen, and a light press of R to destroy and of L to place.
 * The click at the bottom of a trigger does nothing of its own: it is too easily made by accident. */
const ButtonMap pad_map[] = {
	{ PAD_BUTTON_UP, IN_UP }, { PAD_BUTTON_DOWN, IN_DOWN }, { PAD_BUTTON_LEFT, IN_LEFT }, { PAD_BUTTON_RIGHT, IN_RIGHT },
	{ PAD_BUTTON_A, IN_SELECT | IN_JUMP }, { PAD_BUTTON_B, IN_BACK }, { PAD_BUTTON_X, IN_CYCLE },
	{ PAD_BUTTON_Y, IN_DEBUG | IN_INVENTORY }, { PAD_TRIGGER_Z, IN_QUICK }, { PAD_BUTTON_START, IN_PAUSE }
};

/* Sets the survival rules for the current world and clears survival state. Creative and survival both start with an empty inventory. */
/* What stands in one dimension. Going to the other starts here, as a new world does. */
void reset_place_state(void)
{
	chest_lids_reset();
	blockticks_reset();
	bdata_reset();
	tile_reset();
	memset(entities, 0, sizeof(entities));
	mobs_reset();
	arrows_reset();
	boats_reset();
	carts_reset();
	structures_reset();
	villages_reset();
	relics_reset();
	trade_reset();
	redstone_reset();
	signs_reset();
	projectiles_reset();
	fishing_reset();
	blast_reset();
	particles_reset();
}

void reset_survival_state(void)
{
	int i;
	survival_active = world_settings.game_mode == GAME_MODE_SURVIVAL;
	survival_peaceful = world_settings.difficulty == DIFFICULTY_PEACEFUL;
	player_flying = 0;
	spectator_mode = 0;
	sneak_latched = 0;
	if (fullbright) {
		fullbright = 0;
		update_light_curve();
	}
	for (i = 0; i < INVENTORY_SLOTS; ++i) {
		memset(&inventory[i], 0, sizeof inventory[i]);
		inventory[i].count = 0;
	}
	memset(armor, 0, sizeof armor);
	bed_set = 0;
	effects_clear();
	achievements_reset();
	names_reset();
	books_reset();
	player_air = PLAYER_AIR_MAX;
	hotbar_selection = 0;
	inventory_open = 0;
	container_kind = 0;
	memset(&held_stack, 0, sizeof held_stack);
	held_stack.count = 0;
	health = HEALTH_MAX;
	food = FOOD_MAX;
	exhaustion = 0.0f;
	saturation = 5.0f;
	experience = 0;
	reset_place_state();
	maps_reset();
	progress_reset();
	weather_reset();
	heal_timer = 0.0f;
	starve_timer = 0.0f;
	fall_peak = player_y;
	break_progress = 0.0f;
	break_total = 0.0f;
	selected_block = hand_block();
}

/* Drops the inventory and experience where the player died and puts up the death screen. */
static void kill_player(void)
{
	u32 score = experience;
	drop_all_items();
	inventory_open = 0;
	effects_clear();
	fishing_reset();
	boats_leave();
	carts_leave();
	mobs_leave();
	bow_cancel();
	health = 0.0f;
	break_progress = 0.0f;
	break_total = 0.0f;
	stat_died();
	show_death_screen(score);
}

/* Respawn: full vitals, at the bed or about the world spawn. */
void player_revive(void)
{
	player_air = PLAYER_AIR_MAX;
	saturation = 5.0f;
	respawn_player();
	hotbar_selection = 0;
	health = HEALTH_MAX;
	food = FOOD_MAX;
	exhaustion = 0.0f;
	heal_timer = 0.0f;
	starve_timer = 0.0f;
	selected_block = hand_block();
}

/* Regeneration, hunger drain, starvation and death. Runs once per simulation tick in survival. */
f32 player_air = PLAYER_AIR_MAX;

/* Drowning, from Entity.onEntityUpdate: a submerged head loses a tick of air each tick, and 20 ticks past empty it takes two points and starts over. */
static void update_air(f32 dt)
{
	int eye = block_at(floor_to_int(player_x), floor_to_int(player_y), floor_to_int(player_z));
	if (is_fluid(eye) && fluid_kind(eye) == FLUID_WATER && effect_amp(FX_WATER_BREATH) < 0 && !spectator_mode) {
		player_air -= dt * 20.0f / (f32)(armor_ench(EN_RESPIRATION) + 1); /* Respiration keeps the breath all but one tick in level + 1 */
		if (player_air <= -20.0f) {
			player_air = 0.0f;
			hurt_player_raw(2.0f);
		}
	} else {
		player_air = PLAYER_AIR_MAX;
	}
}

void update_survival(f32 dt)
{
	if (!survival_active) return;
	update_air(dt);
	{
		/* EntityPlayer.onLivingUpdate: peaceful gives a point back every second */
		static f32 ease_timer;
		ease_timer += survival_peaceful ? dt : 0.0f;
		if (ease_timer >= 1.0f) {
			ease_timer -= 1.0f;
			if (health > 0.0f && health < HEALTH_MAX) health = fminf(health + 1.0f, HEALTH_MAX);
		}
	}
	if (health > 0.0f && health < HEALTH_MAX && food >= FOOD_REGEN_MIN) {
		heal_timer += dt;
		if (heal_timer >= HEAL_INTERVAL) {
			heal_timer -= HEAL_INTERVAL;
			health += 1.0f;
			if (health > HEALTH_MAX) health = HEALTH_MAX;
			if (!survival_peaceful) exhaustion += EXHAUSTION_PER_HEAL;
		}
	} else {
		heal_timer = 0.0f;
	}
	if (survival_peaceful) {
		exhaustion = 0.0f;
	} else {
		while (exhaustion >= EXHAUSTION_LIMIT) {
			exhaustion -= EXHAUSTION_LIMIT;
			if (saturation > 0.0f) saturation = saturation > 1.0f ? saturation - 1.0f : 0.0f;
			else if (food > 0.0f) food -= 1.0f;
		}
	}
	if (!survival_peaceful && food <= 0.0f) {
		starve_timer += dt;
		if (starve_timer >= HEAL_INTERVAL) {
			starve_timer -= HEAL_INTERVAL;
			/* FoodStats: easy stops at five hearts, normal at half a heart, hard starves to death */
			if (world_settings.difficulty == DIFFICULTY_HARD || (world_settings.difficulty == DIFFICULTY_NORMAL && health > 1.0f) || health > 10.0f) { damage_kind = DMG_STARVE; hurt_player_raw(1.0f); }
		}
	} else {
		starve_timer = 0.0f;
	}
	if (health <= 0.0f) kill_player();
}
