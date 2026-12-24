#pragma once
#include "common.h"

typedef enum {
	SOUND_CATEGORY_MASTER, SOUND_CATEGORY_MUSIC, SOUND_CATEGORY_RECORDS, SOUND_CATEGORY_WEATHER,
	SOUND_CATEGORY_BLOCKS, SOUND_CATEGORY_HOSTILE, SOUND_CATEGORY_NEUTRAL, SOUND_CATEGORY_PLAYERS,
	SOUND_CATEGORY_AMBIENT, SOUND_CATEGORY_COUNT
} SoundCategory;

/* SPECIAL is the one-off cue of a mob: a slime's jump, an enderman's teleport, a wolf shaking. The BIG events are the larger slimes' version of hurt, death and special. */
typedef enum { SOUND_MOB_AMBIENT, SOUND_MOB_HURT, SOUND_MOB_DEATH, SOUND_MOB_STEP, SOUND_MOB_ATTACK, SOUND_MOB_SPECIAL, SOUND_MOB_HURT_BIG, SOUND_MOB_DEATH_BIG, SOUND_MOB_SPECIAL_BIG, SOUND_MOB_GALLOP, SOUND_MOB_WOOD, SOUND_MOB_BREATHE, SOUND_MOB_EVENT_COUNT } MobSoundEvent;
/* Voices that are not a mob kind of their own. */
#define SOUND_KIND_DONKEY MOB_COUNT
#define SOUND_KIND_SKELETON_HORSE (MOB_COUNT + 1)
#define SOUND_KIND_ZOMBIE_HORSE (MOB_COUNT + 2)
#define SOUND_KIND_FIREWORK (MOB_COUNT + 3) /* loaded like a mob's clips, so rockets cost no memory until one is held */
#define SOUND_KIND_PORTAL (MOB_COUNT + 4) /* the same for the Nether portal */
#define SOUND_KINDS (MOB_COUNT + 5)
typedef enum { FIREWORK_LAUNCH, FIREWORK_BLAST, FIREWORK_LARGE_BLAST, FIREWORK_TWINKLE } FireworkSound;

/*
 * Sound module. Owns the libasnd output and streams Ogg Vorbis files from the SD card.
 * Mojang's audio is not in the repository. Ogg Vorbis files are read from the SD card at runtime:
 * sd:/wii-blocks/music/menu1.ogg to menu4.ogg for the title screens,
 * sd:/wii-blocks/music/survival/, sd:/wii-blocks/music/creative/ and sd:/wii-blocks/music/nether/ while a world is loaded,
 * and sd:/wii-blocks/sounds/dig/ and sounds/step/ per material for block breaks and footsteps,
 * sd:/wii-blocks/sounds/liquid/ for splashes, swimming, flowing water and lava, and
 * sd:/wii-blocks/sounds/mob/<mob>/{ambient,hurt,death,step}<n>.ogg for mob sounds.
 * Clips are decoded at startup, so playing them does not decode anything.
 * tools/prepare_sounds.py stages the files from a local Minecraft 1.7.10 install.
 */
void sound_init(void);
void sound_shutdown(void); /* before exit */
/* world_busy: pass true while the world is loading, so new music waits. */
void sound_update(int world_busy);
u32 sound_last_work_us(void);
void music_play_menu(void);
/* survival: true for survival music, false for creative music. */
void music_play_game(int survival);
void music_stop(void);
void sound_play_click(void);
void sound_play_click_at(f32 x, f32 y, f32 z, f32 volume, f32 pitch); /* random.click of a block */
/* block: the block broken or stood on, which picks the sound material. */
void sound_play_break(int block);
void sound_play_place(int block);
void sound_play_step(int block);
/* block: the block being mined in survival, which picks the sound material. */
void sound_play_hit(int block);
void sound_play_splash(void);
void sound_play_swim(void);
/* Anything but the player going into the water or moving through it: speed in blocks a tick, which is how loud it is. */
void sound_play_wet_at(int splash, f32 speed, f32 x, f32 y, f32 z);
void sound_play_doused_at(f32 x, f32 y, f32 z); /* something alight put out by water */
void sound_play_break_at(int block, f32 x, f32 y, f32 z);
void sound_play_water_flow(f32 x, f32 y, f32 z);
/* pop: true plays the occasional lava pop instead of the lava hiss. */
void sound_play_lava(int pop, f32 x, f32 y, f32 z);
/* Item pickup, orb pickup, an item burnt in lava, and a fire's crackle. */
void sound_play_pop(void);
void sound_play_orb(void);
void sound_play_rain(int volume, int pitch); /* pitch in percent */
void sound_play_thunder(void);
void sound_play_burnt_at(f32 x, f32 y, f32 z); /* an item or orb in lava or fire */
void sound_play_fizz_at(f32 x, f32 y, f32 z); /* lava set hard by water, a torch burnt out */
void sound_play_fuse(void);
void sound_play_fire(f32 x, f32 y, f32 z);
void sound_play_ignite(void);
void sound_play_portal(int entering, f32 x, f32 y, f32 z); /* its hum, or the swirl of one who steps in */
void sound_play_firework(FireworkSound cue, f32 x, f32 y, f32 z);
void sound_play_smash_at(f32 x, f32 y, f32 z); /* a thrown bottle breaking */
void sound_play_primed_at(f32 x, f32 y, f32 z); /* a creeper starting to swell */
void sound_play_eat(void);
void sound_play_burp(void);
void sound_play_chest(int open);
void sound_play_swallow(void);
void sound_play_item_break(void);
void sound_play_anvil(int broke);
void sound_play_extinguish(void);
/* Starts decoding a mob kind's sounds in the background, so the first sound it makes is not delayed. */
void sound_mob_prefetch(int mob_kind);
void sound_play_player_hurt(void);
int material_is_wood(int block);
void sound_play_door(f32 x, f32 y, f32 z);
void sound_play_piston(int out, f32 x, f32 y, f32 z);
void sound_play_levelup(int level);
void sound_play_note(int instrument, int note, f32 x, f32 y, f32 z);
void sound_play_cave(f32 x, f32 y, f32 z);
/* Jukebox: plays one disc (0 to 11, the ITEM_RECORD_* order) in place of the background music, which resumes when it ends or is stopped. */
void music_play_record(int index);
void music_stop_record(void);
/* How loud the record is from where the player stands, 0 to 1. */
void music_record_gain(f32 gain);
void sound_play_fall(int big, int mob_kind, f32 x, f32 y, f32 z);
void sound_play_mob(int mob_kind, MobSoundEvent event);
/* The same from a place in the world: quieter with distance, panned to the listener, silent past 16 blocks. */
void sound_play_mob_at(int mob_kind, MobSoundEvent event, f32 x, f32 y, f32 z);
/* volume is the vanilla getSoundVolume (1 normal, above 1 carries farther), child raises the pitch by half as for a baby. */
void sound_play_mob_ex(int mob_kind, MobSoundEvent event, f32 x, f32 y, f32 z, f32 volume, int child);
/* The same with the pitch multiplied, as a few mobs do for one of their sounds. */
void sound_play_mob_pitched(int mob_kind, MobSoundEvent event, f32 x, f32 y, f32 z, f32 volume, int child, f32 pitch_scale);
void sound_play_mob_step_at(int mob_kind, int block, f32 x, f32 y, f32 z);
void sound_play_mob_step(int mob_kind, int block);
/* pitch: 1.0 is normal. Played when a bow or skeleton looses an arrow, from random.bow. */
void sound_play_bow(f32 pitch);
void sound_play_bow_at(f32 pitch, f32 x, f32 y, f32 z);
void sound_play_fuse_at(f32 x, f32 y, f32 z);
/* The one rolling minecart that is heard: volume 0 to 1, 0 for none. Called every frame. */
void sound_minecart(f32 volume, f32 x, f32 y, f32 z);
void sound_minecart_inside(f32 volume); /* the wind and rattle for who rides one, likewise */
/* Played when an arrow hits a block or a target, from random.bowhit. */
void sound_play_bowhit_at(f32 x, f32 y, f32 z);
void sound_play_landing_at(int block, f32 x, f32 y, f32 z); /* the ground a mob fell onto */
void sound_play_bite_at(f32 x, f32 y, f32 z); /* a fish on the hook */
void sound_play_explosion(void);
void sound_play_explosion_at(f32 x, f32 y, f32 z);
void sound_play_anvil_land_at(f32 x, f32 y, f32 z);
u8 sound_get_category_volume(SoundCategory category);
void sound_set_category_volume(SoundCategory category, u8 volume);
