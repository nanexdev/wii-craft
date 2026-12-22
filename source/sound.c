#include "sound.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <asndlib.h>
#include <ogc/lwp.h>
#include <ogc/semaphore.h>
#include <ogc/cache.h>
#include "blocks.h"
#include "mobs.h"
#include "state.h"
#include "mem2.h"

/* stb_vorbis is vendored as a public domain single-file decoder. Its implementation is built separately (see Makefile). */
#define STB_VORBIS_HEADER_ONLY
#include "../third_party/stb_vorbis.c"

#define SOUND_MUSIC_VOICE 0
#define SOUND_CLICK_VOICE 1
#define SOUND_BREAK_VOICE 2
#define SOUND_STEP_VOICE 3
#define SOUND_WATER_VOICE 4
#define SOUND_LAVA_VOICE 5
#define SOUND_SPLASH_VOICE 6
#define SOUND_SWIM_VOICE 7
#define SOUND_HIT_VOICE 8
#define SOUND_MOB_AMBIENT_VOICE 9
#define SOUND_MOB_HURT_VOICE 10
#define SOUND_MOB_DEATH_VOICE 11
#define SOUND_BOW_VOICE 12
#define SOUND_BOWHIT_VOICE 13
#define SOUND_MOB_ATTACK_VOICE 14
#define SOUND_EXPLOSION_VOICE 15
#define MUSIC_VOLUME 128
#define MUSIC_CHUNK_FRAMES 1024 /* about 23 ms of audio per decode, so one decode costs less than a frame */
#define MUSIC_IO_BUFFER 16384 /* stdio buffer for the SD card, so the decoder does fewer small reads */
#define MUSIC_GAP_MS 20000
#define MUSIC_DIRECTORY WORLD_DIRECTORY "/music"
#define GAME_MUSIC_GAP_MIN_MS 600000 /* In-game music waits 10 to 20 minutes between tracks, as Minecraft does */
#define GAME_MUSIC_GAP_RANGE_MS 600000
#define CLICK_VOLUME 160
#define BREAK_VOLUME 200
#define STEP_VOLUME 60
#define BREAK_PITCH_PERCENT 80 /* Minecraft digs at 0.8 times the normal pitch */
#define HIT_VOLUME 50
#define HIT_PITCH_PERCENT 50 /* Minecraft plays the mining hit at half pitch */
#define SPLASH_VOLUME 110
#define SWIM_VOLUME 90
#define WATER_VOLUME 60
#define LAVA_VOLUME 70
#define SFX_VARIANTS 9
#define MOB_SFX_VARIANTS 2 /* the first two of each vanilla clip list: at the 48 kHz mixer rate each clip costs twice the PCM it did at 22 kHz */
#define SFX_DIRECTORY WORLD_DIRECTORY "/sounds"
#define BOW_VOLUME 100
#define MOB_AMBIENT_VOLUME 70
#define MOB_HURT_VOLUME 100
#define MOB_DEATH_VOLUME 110
#define MOB_ATTACK_VOLUME 100
#define EXPLOSION_VOLUME 120
#define MOB_STEP_VOLUME 38 /* vanilla mob playStepSound volume 0.15 */
#define MUSIC_NONE 0
#define MUSIC_MENU 1
#define MUSIC_SURVIVAL 2
#define MUSIC_CREATIVE 3
#define MUSIC_RECORD 4
#define music_category() (music_wanted == MUSIC_RECORD ? SOUND_CATEGORY_RECORDS : SOUND_CATEGORY_MUSIC)

/* Ogg Vorbis only. Raw PCM stalled on the SD card, so it is not supported. */
static const char *const menu_music_files[] = {
	MUSIC_DIRECTORY "/menu1.ogg",
	MUSIC_DIRECTORY "/menu2.ogg",
	MUSIC_DIRECTORY "/menu3.ogg",
	MUSIC_DIRECTORY "/menu4.ogg",
};
#define MENU_MUSIC_COUNT ((int)(sizeof(menu_music_files) / sizeof(menu_music_files[0])))

/* Survival in-game music: the twelve game tracks of Minecraft 1.7.10. */
static const char *const survival_music_files[] = {
	MUSIC_DIRECTORY "/survival/calm1.ogg",
	MUSIC_DIRECTORY "/survival/calm2.ogg",
	MUSIC_DIRECTORY "/survival/calm3.ogg",
	MUSIC_DIRECTORY "/survival/hal1.ogg",
	MUSIC_DIRECTORY "/survival/hal2.ogg",
	MUSIC_DIRECTORY "/survival/hal3.ogg",
	MUSIC_DIRECTORY "/survival/hal4.ogg",
	MUSIC_DIRECTORY "/survival/nuance1.ogg",
	MUSIC_DIRECTORY "/survival/nuance2.ogg",
	MUSIC_DIRECTORY "/survival/piano1.ogg",
	MUSIC_DIRECTORY "/survival/piano2.ogg",
	MUSIC_DIRECTORY "/survival/piano3.ogg",
};
#define SURVIVAL_MUSIC_COUNT ((int)(sizeof(survival_music_files) / sizeof(survival_music_files[0])))

/* Creative in-game music: the six creative tracks of Minecraft 1.7.10. */
static const char *const creative_music_files[] = {
	MUSIC_DIRECTORY "/creative/creative1.ogg",
	MUSIC_DIRECTORY "/creative/creative2.ogg",
	MUSIC_DIRECTORY "/creative/creative3.ogg",
	MUSIC_DIRECTORY "/creative/creative4.ogg",
	MUSIC_DIRECTORY "/creative/creative5.ogg",
	MUSIC_DIRECTORY "/creative/creative6.ogg",
};
#define CREATIVE_MUSIC_COUNT ((int)(sizeof(creative_music_files) / sizeof(creative_music_files[0])))

static int sound_ready;
static int music_wanted;
static const char *const *music_files;
static int music_file_count;

/*
 * The sound thread. Opening an Ogg file takes tens of milliseconds: the card has to be searched, the decoder built, and for a clip
 * the end of the file looked up. Decoding takes a few more. None of that may hold up a frame, so it runs in a thread below the
 * game's priority, which gets the CPU only while the game sleeps until the next picture.
 *
 * The game can interrupt the thread anywhere, but never the other way round. The thread touches files, decoders and the buffers
 * handed to it, nothing else: voices, clip tables and the MEM2 pool, which has no lock, belong to the game.
 */
#define SOUND_THREAD_PRIORITY 40 /* the game runs at GAME_THREAD_PRIORITY */
#define GAME_THREAD_PRIORITY 64 /* what libogc starts main with */
#define SOUND_THREAD_STACK (96 * 1024)
#define compiler_barrier() __asm__ __volatile__("" : : : "memory") /* one core: the order of writes only has to survive the compiler */
static u8 sound_thread_stack[SOUND_THREAD_STACK] ATTRIBUTE_ALIGN(32);
static lwp_t sound_thread;
static sem_t sound_wake;
static volatile int sound_quit;
static int sound_threaded; /* 0 when the thread could not start: its work is then done a step per frame */

/*
 * Music goes through a ring of decoded chunks. The thread adds at music_written and the game hands them to the voice at music_read.
 * The game starts a track from IDLE; the thread moves it on to PLAYING and ENDED. music_cancel asks the thread to drop the track
 * whatever it is doing, and only when it is 0 again does the state count.
 */
enum { TRACK_IDLE, TRACK_OPEN, TRACK_PLAYING, TRACK_ENDED };
#define MUSIC_RING 16 /* 0.7 seconds of a 22 kHz track */
#define MUSIC_RING_HELD 3 /* chunks behind music_read that the voice may still be playing */
#define MUSIC_PREFILL 4 /* chunks to have before the voice starts */
static s16 *music_buffer; /* MUSIC_RING chunks */
static int music_frames[MUSIC_RING];
static volatile u32 music_written, music_read;
static volatile int music_state, music_cancel;
static char music_path[96];
static stb_vorbis *music_stream; /* the thread's */
static u32 music_rate;
static u64 music_next_start;
static int music_last_index = -1;
static u32 sound_rng;
static s16 *click_buffer;
static u32 click_bytes;
static u32 click_rate;
static int click_stereo;
static u32 sound_work_us;
static u8 sound_category_volume[SOUND_CATEGORY_COUNT] = { 100, 100, 100, 100, 100, 100, 100, 100, 100 };
static u8 voice_base_volume[MAX_SND_VOICES];
static SoundCategory voice_category[MAX_SND_VOICES];

static int scaled_volume(int volume, SoundCategory category)
{
	volume = volume * sound_category_volume[SOUND_CATEGORY_MASTER] / 100;
	if (category != SOUND_CATEGORY_MASTER) volume = volume * sound_category_volume[category] / 100;
	return volume;
}

static void update_voice_volume(int voice)
{
	int volume;
	if (!sound_ready || ASND_StatusVoice(voice) == SND_UNUSED) return;
	volume = scaled_volume(voice_base_volume[voice], voice_category[voice]);
	ASND_ChangeVolumeVoice(voice, volume, volume);
}

u8 sound_get_category_volume(SoundCategory category)
{
	if (category < 0 || category >= SOUND_CATEGORY_COUNT) return 100;
	return sound_category_volume[category];
}

void sound_set_category_volume(SoundCategory category, u8 volume)
{
	int voice;
	if (category < 0 || category >= SOUND_CATEGORY_COUNT) return;
	if (volume > 100) volume = 100;
	sound_category_volume[category] = volume;
	for (voice = 0; voice < MAX_SND_VOICES; ++voice)
		if (category == SOUND_CATEGORY_MASTER || voice_category[voice] == category) update_voice_volume(voice);
}

/* Xorshift random number, seeded from the clock. Used for track order and sound variants. */
static u32 sound_random(void)
{
	if (!sound_rng) sound_rng = (u32)gettime() | 1u;
	sound_rng ^= sound_rng << 13;
	sound_rng ^= sound_rng >> 17;
	sound_rng ^= sound_rng << 5;
	return sound_rng;
}

void music_stop_record(void);

/* Sets when the next track may start. Menu music waits MUSIC_GAP_MS. In-game music waits 10 to 20 minutes, as Minecraft does. */
static void music_wait(void)
{
	u32 gap_ms = MUSIC_GAP_MS;
	if (music_wanted == MUSIC_RECORD) { /* a disc plays once: the music before it comes back */
		music_stop_record();
		return;
	}
	if (music_wanted == MUSIC_SURVIVAL || music_wanted == MUSIC_CREATIVE) gap_ms = GAME_MUSIC_GAP_MIN_MS + sound_random() % GAME_MUSIC_GAP_RANGE_MS;
	music_next_start = gettime() + millisecs_to_ticks(gap_ms);
}

/* Random track from the current list. Never picks the track that just played, so it does not repeat back to back. */
static int music_pick_index(void)
{
	int count = music_file_count;
	int choices = count > 1 ? count - 1 : 1;
	int index = (int)(sound_random() % (u32)choices);
	if (music_last_index >= 0 && count > 1 && index >= music_last_index) index++;
	music_last_index = index;
	return index;
}

static s16 *music_chunk(u32 index)
{
	return music_buffer + (index % MUSIC_RING) * MUSIC_CHUNK_FRAMES * 2;
}

/* Sound thread. Closes the Ogg stream, which also closes its file. */
static void music_release_source(void)
{
	if (music_stream) stb_vorbis_close(music_stream);
	music_stream = NULL;
}

/* Sound thread. Opens the track at music_path. Returns 0 when it cannot be played. */
static int music_open_source(void)
{
	int error = 0;
	stb_vorbis_info info;
	FILE *file = fopen(music_path, "rb");
	if (!file) return 0;
	/* stb_vorbis owns the file from here and closes it on failure or on close. */
	setvbuf(file, NULL, _IOFBF, MUSIC_IO_BUFFER);
	music_stream = stb_vorbis_open_file(file, 1, &error, NULL);
	if (!music_stream) return 0;
	info = stb_vorbis_get_info(music_stream);
	music_rate = (u32)info.sample_rate;
	if (info.channels >= 1 && info.sample_rate >= 1) return 1;
	music_release_source();
	return 0;
}

/* Sound thread. One step of the music: drop, open or one chunk. Returns 0 when there is nothing to do. */
static int music_work(void)
{
	int frames;
	if (music_cancel) {
		music_release_source();
		music_written = music_read = 0;
		music_state = TRACK_IDLE;
		compiler_barrier();
		music_cancel = 0;
		return 1;
	}
	if (music_state == TRACK_OPEN) {
		int opened = music_open_source();
		compiler_barrier();
		music_state = opened ? TRACK_PLAYING : TRACK_ENDED;
		return 1;
	}
	if (music_state != TRACK_PLAYING || music_written - music_read >= MUSIC_RING - MUSIC_RING_HELD) return 0;
	frames = stb_vorbis_get_samples_short_interleaved(music_stream, 2, music_chunk(music_written), MUSIC_CHUNK_FRAMES * 2);
	if (frames <= 0) {
		music_release_source();
		music_state = TRACK_ENDED;
		return 1;
	}
	DCFlushRange(music_chunk(music_written), (u32)frames * 4);
	music_frames[music_written % MUSIC_RING] = frames;
	compiler_barrier();
	music_written = music_written + 1;
	return 1;
}

/* Asks the sound thread for a random track from the current list. */
static void music_open_track(void)
{
	snprintf(music_path, sizeof music_path, "%s", music_files[music_pick_index()]);
	music_written = music_read = 0;
	compiler_barrier();
	music_state = TRACK_OPEN;
}

/* Hands decoded chunks to the voice. A voice that ran dry, or has not begun, starts once a few chunks are there: libasnd stops a voice with nothing queued. */
static void music_feed_voice(void)
{
	const int ended = music_state == TRACK_ENDED;
	u32 ready = music_written - music_read;
	if (ASND_StatusVoice(SOUND_MUSIC_VOICE) == SND_UNUSED) {
		const int volume = scaled_volume(MUSIC_VOLUME, music_category());
		if (!ready && ended) { /* played to the end, or the file could not be opened */
			music_state = TRACK_IDLE;
			music_wait();
			return;
		}
		if (ready < MUSIC_PREFILL && !ended) return;
		ASND_SetVoice(SOUND_MUSIC_VOICE, VOICE_STEREO_16BIT, (s32)music_rate, 0, music_chunk(music_read), music_frames[music_read % MUSIC_RING] * 4, volume, volume, NULL);
		voice_base_volume[SOUND_MUSIC_VOICE] = MUSIC_VOLUME;
		voice_category[SOUND_MUSIC_VOICE] = music_category();
		music_read = music_read + 1;
		--ready;
	}
	if (ready && ASND_TestVoiceBufferReady(SOUND_MUSIC_VOICE)) {
		ASND_AddVoice(SOUND_MUSIC_VOICE, music_chunk(music_read), music_frames[music_read % MUSIC_RING] * 4);
		music_read = music_read + 1;
	}
}

/* Decodes the button click from sd:/wii-blocks/sounds/click.ogg into RAM once at startup; it is no longer linked into the program. */
static void click_build(void)
{
	int channels = 0, rate = 0;
	short *decoded = NULL;
	int frames = stb_vorbis_decode_filename(SFX_DIRECTORY "/click.ogg", &channels, &rate, &decoded);
	if (frames <= 0 || channels < 1 || channels > 2 || rate < 1 || !decoded) return;
	click_bytes = (u32)frames * (u32)channels * 2u;
	click_buffer = memalign(32, click_bytes);
	if (!click_buffer) {
		free(decoded);
		return;
	}
	memcpy(click_buffer, decoded, click_bytes);
	free(decoded);
	DCFlushRange(click_buffer, click_bytes);
	click_stereo = channels == 2;
	click_rate = (u32)rate;
}

/* One decoded break or step sound: 16-bit PCM, mono or stereo, at its own sample rate. */
typedef struct {
	s16 *pcm;
	u32 frames;
	u32 rate;
	int stereo;
} SfxClip;

/* The numbered variants of one material. Each play picks one at random. */
typedef struct {
	SfxClip clip[SFX_VARIANTS];
	int count;
} SfxSet;

/* Sound materials as in Minecraft 1.7.10. The names match the folders in sd:/wii-blocks/sounds/. */
enum { MAT_CLOTH, MAT_GRASS, MAT_GRAVEL, MAT_SAND, MAT_SNOW, MAT_STONE, MAT_WOOD, MAT_GLASS, MAT_LADDER, MAT_COUNT, MAT_METAL = MAT_COUNT, MAT_ANVIL };
static const char *const material_names[MAT_COUNT] = {"cloth", "grass", "gravel", "sand", "snow", "stone", "wood", "glass", "ladder"};
static SfxSet sfx_anvil;
static SfxSet sfx_anvil_use, sfx_anvil_break;
static SfxSet sfx_dig[MAT_COUNT];
static SfxSet sfx_step[MAT_COUNT];
/* Liquid clips, one set each. Names match sd:/wii-blocks/sounds/liquid/. */
static SfxSet sfx_splash;
static SfxSet sfx_swim;
static SfxSet sfx_water;
static SfxSet sfx_lava;
static SfxSet sfx_lavapop;
/* random.pop (an item picked up), random.orb (an orb), random.fizz (an item burnt by lava) and fire.fire (a crackle), from sounds/random/. */
static SfxSet sfx_pop;
static SfxSet sfx_orb;
static SfxSet sfx_fizz, sfx_fuse;
static SfxSet sfx_fire;
static SfxSet sfx_ignite;
static SfxSet sfx_door_open, sfx_door_close, sfx_levelup, sfx_note[5], sfx_cave, sfx_player_hurt, sfx_fall_big, sfx_fall_small, sfx_eat, sfx_burp, sfx_itembreak, sfx_chest_open, sfx_chest_close, sfx_drink, sfx_rain, sfx_thunder;
/* Arrow clips from sounds/random/. random.bow is one file, random.bowhit has four variants. */
static SfxSet sfx_bow;
static SfxSet sfx_bowhit;
static SfxSet sfx_explode;
static SfxSet sfx_mob[SOUND_KINDS][SOUND_MOB_EVENT_COUNT];
static const char *const mob_sound_names[SOUND_KINDS] = {
	"pig", "cow", "sheep", "chicken", "zombie", "skeleton", "creeper", "spider", "wolf", "ocelot", "enderman", "cave_spider", "silverfish", "zombie_pigman", "squid", "mooshroom", "bat", "slime", "magma_cube", "ghast", "blaze", "snow_golem", "villager", "iron_golem", "horse", "witch", "giant", "wither", "ender_dragon", "ender_crystal", "donkey", "skeleton_horse", "zombie_horse" };
static const char *const mob_sound_events[SOUND_MOB_EVENT_COUNT] = { "ambient", "hurt", "death", "step", "attack", "special", "hurt_big", "death_big", "special_big", "gallop" };

static int mob_is_hostile(int mob_kind)
{
	switch (mob_kind) {
	case MOB_ZOMBIE:
	case MOB_SKELETON:
	case MOB_CREEPER:
	case MOB_SPIDER:
	case MOB_ENDERMAN:
	case MOB_CAVE_SPIDER:
	case MOB_SILVERFISH:
	case MOB_PIGZOMBIE:
	case MOB_SLIME:
	case MOB_MAGMA_CUBE:
	case MOB_GHAST:
	case MOB_BLAZE:
	case MOB_WITCH:
	case MOB_GIANT:
	case MOB_WITHER:
	case MOB_ENDER_DRAGON:
		return 1;
	default:
		return 0;
	}
}

static int mob_sound_mix(f32 x, f32 y, f32 z, f32 volume, f32 *gain, f32 *pan);
static SoundCategory mob_category(int mob_kind)
{
	return mob_is_hostile(mob_kind) ? SOUND_CATEGORY_HOSTILE : SOUND_CATEGORY_NEUTRAL;
}

/* Decodes one Ogg file into RAM. Returns 1 on success. Decoding happens once at startup, never during play. */
static int sfx_load_clip(const char *path, SfxClip *clip)
{
	int channels = 0, rate = 0;
	short *decoded = NULL;
	int frames = stb_vorbis_decode_filename(path, &channels, &rate, &decoded);
	u32 bytes;
	if (frames <= 0 || channels < 1 || channels > 2 || rate < 1 || !decoded) {
		free(decoded);
		return 0;
	}
	bytes = (u32)frames * (u32)channels * 2u;
	/* The PCM lives in MEM2: the 24 MB of MEM1 is nearly all taken by the world's chunk array and the GX FIFO, and sound there starved the heap. */
	clip->pcm = mem2_alloc(bytes);
	if (!clip->pcm) clip->pcm = memalign(32, bytes);
	if (!clip->pcm) {
		free(decoded);
		return 0;
	}
	memcpy(clip->pcm, decoded, bytes);
	free(decoded);
	DCFlushRange(clip->pcm, bytes);
	clip->frames = (u32)frames;
	clip->rate = (u32)rate;
	clip->stereo = channels == 2;
	return 1;
}

/* Loads the numbered variants of one material, such as dig/stone1.ogg onward. Stops at the first missing file. */
static void sfx_load_set_limit(SfxSet *set, const char *kind, const char *name, int limit)
{
	int n;
	for (n = 1; n <= limit; ++n) {
		char path[96];
		snprintf(path, sizeof path, SFX_DIRECTORY "/%s/%s%d.ogg", kind, name, n);
		if (!sfx_load_clip(path, &set->clip[set->count])) break;
		set->count++;
	}
}

static void sfx_load_set(SfxSet *set, const char *kind, const char *name)
{
	sfx_load_set_limit(set, kind, name, SFX_VARIANTS);
}

/* Sound type of a block, from the step sounds registered in the 1.7.10 jar (Block.soundTypeX). Metal is the stone sound at pitch 1.5 and the anvil the stone sound at volume 0.3; glass breaks with dig.glass and is placed and walked on with stone; a ladder breaks as wood and steps with step.ladder. Blocks not listed use stone, as the jar's default does. */
static int material_for_block(int block)
{
	if (block == BLOCK_GRASS || block == BLOCK_SNOWY_GRASS || block == BLOCK_MYCELIUM || block == BLOCK_LEAVES ||
		(block >= BLOCK_BIRCH_LEAVES && block <= BLOCK_DARK_OAK_LEAVES) ||
		(block >= BLOCK_TALL_GRASS && block <= BLOCK_OXEYE_DAISY) ||
		(block >= BLOCK_VINE && block <= BLOCK_VINE_SOUTH) ||
		block == BLOCK_SPONGE || block == BLOCK_TNT || block == BLOCK_HAY_BLOCK || block == BLOCK_LILY_PAD)
		return MAT_GRASS;
	if (block == BLOCK_DIRT || block == BLOCK_GRAVEL || block == BLOCK_PODZOL || block == BLOCK_CLAY || block == BLOCK_FARMLAND)
		return MAT_GRAVEL;
	if (block == BLOCK_WHEAT || block == BLOCK_CARROTS || block == BLOCK_POTATOES || block == BLOCK_PUMPKIN_STEM || block == BLOCK_MELON_STEM)
		return MAT_GRASS;
	if (block == BLOCK_SAND || block == BLOCK_RED_SAND || block == BLOCK_SOUL_SAND)
		return MAT_SAND;
	if (block == BLOCK_SNOW || block == BLOCK_SNOW_LAYER)
		return MAT_SNOW;
	if (is_double_plant(block) || block == BLOCK_ACACIA_SAPLING)
		return MAT_GRASS;
	if (block >= BLOCK_WHITE_STAINED_GLASS && block <= BLOCK_BLACK_STAINED_PANE)
		return MAT_GLASS;
	if ((block >= BLOCK_SPRUCE_STAIRS && block <= BLOCK_DARK_OAK_STAIRS_SOUTH_TOP) || block == BLOCK_JACK_O_LANTERN || block == BLOCK_COCOA || block == BLOCK_FLOWER_POT)
		return block == BLOCK_FLOWER_POT ? MAT_STONE : MAT_WOOD;
	if (block == BLOCK_CACTUS || block == BLOCK_CAKE || (block >= BLOCK_WHITE_CARPET && block <= BLOCK_BLACK_CARPET) || (block >= BLOCK_WHITE_WOOL && block <= BLOCK_BLACK_WOOL))
		return MAT_CLOTH;
	if (block == BLOCK_ICE || block == BLOCK_PACKED_ICE || block == BLOCK_GLOWSTONE || block == BLOCK_GLASS || block == BLOCK_GLASS_PANE || block == BLOCK_REDSTONE_LAMP_OFF || block == BLOCK_REDSTONE_LAMP_ON)
		return MAT_GLASS;
	if (block == BLOCK_GOLD_BLOCK || block == BLOCK_IRON_BLOCK || block == BLOCK_DIAMOND_BLOCK || block == BLOCK_EMERALD_BLOCK || block == BLOCK_REDSTONE_BLOCK || block == BLOCK_MOB_SPAWNER)
		return MAT_METAL;
	if (block == BLOCK_ANVIL || block == BLOCK_ANVIL_X)
		return MAT_ANVIL;
	if (block >= BLOCK_LADDER && block <= BLOCK_LADDER_SOUTH)
		return MAT_LADDER;
	if (block == BLOCK_LOG || (block >= BLOCK_BIRCH_LOG && block <= BLOCK_DARK_OAK_LOG) ||
		(block >= BLOCK_OAK_PLANKS && block <= BLOCK_DARK_OAK_PLANKS) ||
		(block >= BLOCK_OAK_SLAB && block <= BLOCK_DARK_OAK_SLAB_TOP) ||
		(block >= BLOCK_OAK_STAIRS && block <= BLOCK_OAK_STAIRS_SOUTH_TOP) ||
		block == BLOCK_OAK_DOOR || block == BLOCK_TRAPDOOR || block == BLOCK_FENCE_GATE || block == BLOCK_SIGN_STANDING || block == BLOCK_SIGN_WALL || block == BLOCK_NETHER_WART_CROP ||
		(block >= BLOCK_TORCH && block <= BLOCK_TORCH_SOUTH) ||
		block == BLOCK_CRAFTING_TABLE || block == BLOCK_BED || block == BLOCK_CHEST || block == BLOCK_OAK_FENCE || block == BLOCK_BOOKSHELF || block == BLOCK_PUMPKIN || block == BLOCK_MELON ||
		block == BLOCK_BROWN_MUSHROOM_BLOCK || block == BLOCK_RED_MUSHROOM_BLOCK || block == BLOCK_MUSHROOM_STEM || block == BLOCK_FIRE)
		return MAT_WOOD;
	return MAT_STONE;
}

/* Clips for breaking, placing and stepping, by sound type. */
static const SfxSet *dig_set(int type)
{
	if (type == MAT_METAL || type == MAT_ANVIL) return &sfx_dig[MAT_STONE];
	if (type == MAT_LADDER) return &sfx_dig[MAT_WOOD];
	return &sfx_dig[type];
}

static const SfxSet *place_set(int type)
{
	if (type == MAT_GLASS) return &sfx_step[MAT_STONE]; /* the jar's glass type places with step.stone */
	if (type == MAT_ANVIL) return &sfx_anvil; /* random.anvil_land */
	return dig_set(type);
}

static const SfxSet *step_set(int type)
{
	if (type == MAT_GLASS || type == MAT_METAL || type == MAT_ANVIL) return &sfx_step[MAT_STONE];
	return &sfx_step[type];
}

/* Volume and pitch of the sound type as fractions of vanilla's (1, 1), anvil 0.3 and metal pitch 1.5. */
static f32 type_volume(int type) { return type == MAT_ANVIL ? 0.3f : 1.0f; }
static f32 type_pitch(int type) { return type == MAT_METAL ? 1.5f : 1.0f; }

/* Picks a random variant of a material. Returns NULL if no variant was loaded. */
static const SfxClip *sfx_pick(const SfxSet *set)
{
	if (set->count <= 0) return NULL;
	return &set->clip[sound_random() % (u32)set->count];
}

/* Plays a decoded clip on its own voice. rate_percent scales the sample rate, so 80 plays lower. */
static void sfx_play_pan(int voice, const SfxClip *clip, u32 rate_percent, int volume, SoundCategory category, f32 pan);

static void sfx_play(int voice, const SfxClip *clip, u32 rate_percent, int volume, SoundCategory category)
{
	sfx_play_pan(voice, clip, rate_percent, volume, category, 0.0f);
}

/* pan runs from -1 (left) to 1 (right); the far ear keeps 30 percent so a sound beside the head is not one-sided. */
/*
 * Effects share a pool of voices instead of one fixed voice for each kind of sound. With one voice a kind, two zombies
 * groaning, a step beside a mob's step, or a pile of items popping cut each other off, and a busy spot went quiet. Now a
 * sound takes a free voice; with none free it replaces the quietest-priority, oldest one, unless everything playing
 * matters more. The same clip started again within 40 ms is skipped, as stacked copies only clip the mix.
 */
#define SOUND_POOL_FIRST 2
#define SOUND_DEDUPE_MS 40
typedef struct { u64 started; const void *pcm; u8 priority; } VoiceInfo;
static VoiceInfo voice_info[MAX_SND_VOICES];
static const void *recent_pcm[8];
static u64 recent_time[8];
static int recent_next;

static int voice_priority(int hint)
{
	switch (hint) {
	case SOUND_EXPLOSION_VOICE: return 6;
	case SOUND_MOB_DEATH_VOICE: case SOUND_MOB_HURT_VOICE: case SOUND_MOB_ATTACK_VOICE: return 4;
	case SOUND_BREAK_VOICE: case SOUND_BOW_VOICE: case SOUND_BOWHIT_VOICE: case SOUND_SPLASH_VOICE: return 3;
	case SOUND_HIT_VOICE: case SOUND_SWIM_VOICE: case SOUND_MOB_AMBIENT_VOICE: return 2;
	default: return 1;
	}
}

/* Stops every voice still reading a clip that is about to be freed. */
static void sound_stop_pcm(const void *pcm)
{
	int v;
	for (v = SOUND_POOL_FIRST; v < MAX_SND_VOICES; ++v)
		if (voice_info[v].pcm == pcm && ASND_StatusVoice(v) != SND_UNUSED) {
			ASND_StopVoice(v);
			voice_info[v].pcm = NULL;
		}
}

static void sfx_play_pan(int hint, const SfxClip *clip, u32 rate_percent, int volume, SoundCategory category, f32 pan)
{
	int voice = -1, v, priority = voice_priority(hint), i;
	u64 now = ticks_to_millisecs(gettime());
	if (!sound_ready || !clip) return;
	for (i = 0; i < 8; ++i)
		if (recent_pcm[i] == clip->pcm && now - recent_time[i] < SOUND_DEDUPE_MS) return;
	for (v = SOUND_POOL_FIRST; v < MAX_SND_VOICES && voice < 0; ++v)
		if (ASND_StatusVoice(v) == SND_UNUSED) voice = v;
	if (voice < 0) {
		int worst = -1;
		for (v = SOUND_POOL_FIRST; v < MAX_SND_VOICES; ++v)
			if (worst < 0 || voice_info[v].priority < voice_info[worst].priority || (voice_info[v].priority == voice_info[worst].priority && voice_info[v].started < voice_info[worst].started)) worst = v;
		if (voice_info[worst].priority > priority) return; /* everything playing outranks this */
		voice = worst;
		ASND_StopVoice(voice);
	}
	recent_pcm[recent_next] = clip->pcm;
	recent_time[recent_next] = now;
	recent_next = (recent_next + 1) & 7;
	voice_info[voice].started = now;
	voice_info[voice].pcm = clip->pcm;
	voice_info[voice].priority = (u8)priority;
	ASND_SetVoice(voice, clip->stereo ? VOICE_STEREO_16BIT : VOICE_MONO_16BIT, (s32)(clip->rate * rate_percent / 100), 0,
		clip->pcm, (s32)(clip->frames * (clip->stereo ? 4u : 2u)), scaled_volume((int)(volume * (pan > 0.0f ? 1.0f - 0.7f * pan : 1.0f)), category), scaled_volume((int)(volume * (pan < 0.0f ? 1.0f + 0.7f * pan : 1.0f)), category), NULL);
	voice_base_volume[voice] = (u8)volume;
	voice_category[voice] = category;
}

static void start_sound_thread(void);

void sound_init(void)
{
	int i;
	music_buffer = mem2_alloc(MUSIC_RING * MUSIC_CHUNK_FRAMES * 4);
	if (!music_buffer) music_buffer = memalign(32, MUSIC_RING * MUSIC_CHUNK_FRAMES * 4);
	if (!music_buffer) return;
	ASND_Init();
	ASND_Pause(0);
	click_build();
	for (i = 0; i < MAT_COUNT; ++i) {
		sfx_load_set(&sfx_dig[i], "dig", material_names[i]);
		sfx_load_set(&sfx_step[i], "step", material_names[i]);
	}
	sfx_load_set(&sfx_anvil, "random", "anvil");
	sfx_load_set(&sfx_anvil_use, "random", "anvil_use");
	sfx_load_set(&sfx_anvil_break, "random", "anvil_break");
	sfx_load_set(&sfx_splash, "liquid", "splash");
	sfx_load_set(&sfx_swim, "liquid", "swim");
	sfx_load_set(&sfx_water, "liquid", "water");
	sfx_load_set(&sfx_lava, "liquid", "lava");
	sfx_load_set(&sfx_lavapop, "liquid", "lavapop");
	sfx_load_set(&sfx_pop, "random", "pop");
	sfx_load_set(&sfx_orb, "random", "orb");
	sfx_load_set(&sfx_fizz, "random", "fizz");
	sfx_load_set(&sfx_fuse, "random", "fuse");
	sfx_load_set(&sfx_fire, "random", "fire");
	sfx_load_set(&sfx_ignite, "random", "ignite");
	sfx_load_set(&sfx_eat, "random", "eat");
	sfx_load_set(&sfx_door_open, "random", "door_open");
	sfx_load_set(&sfx_door_close, "random", "door_close");
	sfx_load_set(&sfx_levelup, "random", "levelup");
	sfx_load_set(&sfx_note[0], "note", "harp");
	sfx_load_set(&sfx_note[1], "note", "bd");
	sfx_load_set(&sfx_note[2], "note", "snare");
	sfx_load_set(&sfx_note[3], "note", "hat");
	sfx_load_set(&sfx_note[4], "note", "bassattack");
	sfx_load_set(&sfx_cave, "ambient", "cave");
	sfx_load_set(&sfx_rain, "ambient", "rain");
	sfx_load_set(&sfx_thunder, "ambient", "thunder");
	sfx_load_set(&sfx_player_hurt, "random", "hurt");
	sfx_load_set(&sfx_fall_big, "random", "fallbig");
	sfx_load_set(&sfx_fall_small, "random", "fallsmall");
	sfx_load_set(&sfx_chest_open, "random", "chestopen");
	sfx_load_set(&sfx_chest_close, "random", "chestclosed");
	sfx_load_set(&sfx_drink, "random", "drink");
	sfx_load_set(&sfx_burp, "random", "burp");
	sfx_load_set(&sfx_itembreak, "random", "break");
	sfx_load_set(&sfx_bow, "random", "bow");
	sfx_load_set(&sfx_bowhit, "random", "bowhit");
	sfx_load_set(&sfx_explode, "random", "explode");
	sound_ready = 1;
	start_sound_thread();
}

/* Plays the button click on its own voice, so it never cuts off the music. */
void sound_play_click(void)
{
	if (!sound_ready || !click_buffer) return;
	ASND_StopVoice(SOUND_CLICK_VOICE);
	ASND_SetVoice(SOUND_CLICK_VOICE, click_stereo ? VOICE_STEREO_16BIT : VOICE_MONO_16BIT, (s32)click_rate, 0,
		click_buffer, (s32)click_bytes, scaled_volume(CLICK_VOLUME, SOUND_CATEGORY_MASTER), scaled_volume(CLICK_VOLUME, SOUND_CATEGORY_MASTER), NULL);
	voice_base_volume[SOUND_CLICK_VOICE] = CLICK_VOLUME;
	voice_category[SOUND_CLICK_VOICE] = SOUND_CATEGORY_MASTER;
}

/* Call once per frame. Keeps the music voice fed with the audio the sound thread has decoded. world_busy is true while the world is loading: a new track waits until the terrain near the player is ready, so decoding does not compete with world creation. */
static void mob_load_step(void);
static int sound_thread_step(void);

void sound_update(int world_busy)
{
	u64 start = gettime();
	if (sound_ready && music_wanted != MUSIC_NONE && !music_cancel) {
		if (music_state == TRACK_IDLE) {
			if (!world_busy && gettime() >= music_next_start) music_open_track();
		} else if (music_state != TRACK_OPEN) music_feed_voice();
	}
	if (sound_ready && !world_busy) mob_load_step();
	if (sound_ready) {
		if (sound_threaded) LWP_SemPost(sound_wake);
		else sound_thread_step();
	}
	sound_work_us = (u32)ticks_to_microsecs(diff_ticks(start, gettime()));
}

/* Time spent in the last sound_update() call, for the title timing readout. */
u32 sound_last_work_us(void)
{
	return sound_work_us;
}

/* Plays the break sound of a block, from its material. Called once for each block broken. */
void sound_play_break(int block)
{
	int type = material_for_block(block);
	sfx_play(SOUND_BREAK_VOICE, sfx_pick(dig_set(type)), (u32)(BREAK_PITCH_PERCENT * type_pitch(type)), (int)(BREAK_VOLUME * (type_volume(type) + 1.0f) * 0.5f), SOUND_CATEGORY_BLOCKS);
}

/* ItemBlock.onItemUse: the block's place sound at volume (v + 1) / 2 and pitch 0.8 p, which is the break sound unless the type says otherwise. */
void sound_play_place(int block)
{
	int type = material_for_block(block);
	sfx_play(SOUND_BREAK_VOICE, sfx_pick(place_set(type)), (u32)(BREAK_PITCH_PERCENT * type_pitch(type)), (int)(BREAK_VOLUME * (type_volume(type) + 1.0f) * 0.5f), SOUND_CATEGORY_BLOCKS);
}

/* Plays one footstep on the given block, from its material. Called every step walked on the ground. */
void sound_play_step(int block)
{
	int type = material_for_block(block);
	sfx_play(SOUND_STEP_VOICE, sfx_pick(step_set(type)), (u32)(100.0f * type_pitch(type)), (int)(STEP_VOLUME * type_volume(type)), SOUND_CATEGORY_BLOCKS);
}

/* Plays one mining hit on the block being mined, from its material. Called while the button is held on a block in survival. */
void sound_play_hit(int block)
{
	int type = material_for_block(block);
	sfx_play(SOUND_HIT_VOICE, sfx_pick(step_set(type)), (u32)(HIT_PITCH_PERCENT * type_pitch(type)), (int)(HIT_VOLUME * (type_volume(type) + 1.0f) * 0.5f), SOUND_CATEGORY_BLOCKS);
}

/* Plays a splash when entering water. */
void sound_play_splash(void)
{
	sfx_play(SOUND_SPLASH_VOICE, sfx_pick(&sfx_splash), 100, SPLASH_VOLUME, SOUND_CATEGORY_PLAYERS);
}

/* Plays one swimming stroke. Called every step moved while swimming. */
void sound_play_swim(void)
{
	sfx_play(SOUND_SWIM_VOICE, sfx_pick(&sfx_swim), 100, SWIM_VOLUME, SOUND_CATEGORY_PLAYERS);
}

/* Plays one ambient flowing-water sound. Called from the ambience module, not every frame. */
void sound_play_water_flow(void)
{
	sfx_play(SOUND_WATER_VOICE, sfx_pick(&sfx_water), 100, WATER_VOLUME, SOUND_CATEGORY_AMBIENT);
}

/* Plays one ambient lava sound, or a lava pop when pop is set. Called from the ambience module, not every frame. */
void sound_play_lava(int pop)
{
	sfx_play(SOUND_LAVA_VOICE, sfx_pick(pop ? &sfx_lavapop : &sfx_lava), 100, LAVA_VOLUME, SOUND_CATEGORY_AMBIENT);
}

/* Pitch in percent from a vanilla pitch, kept inside what the mixer resamples cleanly. */
static u32 pitch_percent(f32 pitch)
{
	int p = (int)(pitch * 100.0f);
	return (u32)(p < 40 ? 40 : p > 250 ? 250 : p);
}

static f32 sound_unit(void)
{
	return (f32)(sound_random() % 1000u) / 1000.0f;
}

/* EntityItem pickup: random.pop, volume 0.2, pitch ((r - r) * 0.7 + 1) * 2. */
void sound_play_pop(void)
{
	sfx_play(SOUND_HIT_VOICE, sfx_pick(&sfx_pop), pitch_percent(((sound_unit() - sound_unit()) * 0.7f + 1.0f) * 2.0f), 51, SOUND_CATEGORY_PLAYERS);
}

/* EntityXPOrb pickup: random.orb, volume 0.1, pitch 0.5 * ((r - r) * 0.7 + 1.8). */
void sound_play_orb(void)
{
	sfx_play(SOUND_SWIM_VOICE, sfx_pick(&sfx_orb), pitch_percent(0.5f * ((sound_unit() - sound_unit()) * 0.7f + 1.8f)), 26, SOUND_CATEGORY_PLAYERS);
}

/* TNT lit: game.tnt.primed is random.fuse at volume 1, pitch 1. */
void sound_play_fuse(void)
{
	sfx_play(SOUND_SWIM_VOICE, sfx_pick(&sfx_fuse), 100, 100, SOUND_CATEGORY_AMBIENT);
}

/* An item or orb falling into lava: random.fizz, volume 0.4, pitch 2.0 + 0.4 r. */
void sound_play_fizz(void)
{
	sfx_play(SOUND_LAVA_VOICE, sfx_pick(&sfx_fizz), pitch_percent(2.0f + sound_unit() * 0.4f), 100, SOUND_CATEGORY_AMBIENT);
}

/* World.playAuxSFX 1004, a fire punched out: random.fizz at volume 0.5, pitch 2.6 + (r - r) * 0.8. */
void sound_play_extinguish(void)
{
	sfx_play(SOUND_BREAK_VOICE, sfx_pick(&sfx_fizz), pitch_percent(2.6f + (sound_unit() - sound_unit()) * 0.8f), 50, SOUND_CATEGORY_BLOCKS);
}

/* EntityPlayer.updateItemUse: random.eat at volume 0.5 + 0.5 * (0 or 1), pitch 1 + (r - r) * 0.2. */
void sound_play_eat(void)
{
	sfx_play(SOUND_HIT_VOICE, sfx_pick(&sfx_eat), pitch_percent(1.0f + (sound_unit() - sound_unit()) * 0.2f), 50 + (int)(sound_unit() * 2.0f) * 50, SOUND_CATEGORY_PLAYERS);
}

/* Whether a block sounds like wood: planks, logs, fences, doors and the rest of what Material.wood covers. */
int material_is_wood(int block) { return material_for_block(block) == MAT_WOOD; }

/* A door opened or closed (level event 1003 of 1.7.10): open or close at random, half and half, volume 1, pitch 0.9 to 1, from the middle of the block. */
void sound_play_door(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_CLICK_VOICE, sfx_pick(sound_unit() < 0.5f ? &sfx_door_open : &sfx_door_close), pitch_percent(0.9f + sound_unit() * 0.1f), (int)(100.0f * gain), SOUND_CATEGORY_BLOCKS, pan);
}

/* EntityPlayer.addExperienceLevel: random.levelup at 0.75 of the share of level 30, pitch 1. */
void sound_play_levelup(int level)
{
	f32 share = level > 30 ? 1.0f : (f32)level / 30.0f;
	sfx_play(SOUND_BOWHIT_VOICE, sfx_pick(&sfx_levelup), 100, (int)(share * 75.0f), SOUND_CATEGORY_PLAYERS);
}

/* TileEntityNote.triggerNote: the instrument's clip at volume 3 (so it carries 48 blocks) and pitch 2 ^ ((note - 12) / 12). Instruments: 0 harp, 1 bass drum, 2 snare, 3 hat, 4 bass attack. */
void sound_play_note(int instrument, int note, f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (instrument < 0 || instrument > 4 || !mob_sound_mix(x, y, z, 3.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_BOW_VOICE, sfx_pick(&sfx_note[instrument]), pitch_percent(powf(2.0f, (f32)(note - 12) / 12.0f)), (int)(100.0f * gain), SOUND_CATEGORY_BLOCKS, pan);
}

/* World.func_147467_a: ambient.cave.cave at volume 0.7, pitch 0.8 to 1. */
/* ambient.weather.rain and ambient.weather.thunder */
void sound_play_rain(int volume, int pitch)
{
	sfx_play(SOUND_EXPLOSION_VOICE, sfx_pick(&sfx_rain), (u32)pitch, volume, SOUND_CATEGORY_AMBIENT);
}

void sound_play_thunder(void)
{
	sfx_play(SOUND_EXPLOSION_VOICE, sfx_pick(&sfx_thunder), pitch_percent(0.8f + sound_unit() * 0.2f), 255, SOUND_CATEGORY_AMBIENT);
}

void sound_play_cave(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 0.7f, &gain, &pan)) return;
	sfx_play_pan(SOUND_EXPLOSION_VOICE, sfx_pick(&sfx_cave), pitch_percent(0.8f + sound_unit() * 0.2f), (int)(70.0f * gain), SOUND_CATEGORY_AMBIENT, pan);
}

/* EntityPlayer.getHurtSound: game.player.hurt, one of the three hits at volume 1 and pitch 1 +- 0.2. */
void sound_play_player_hurt(void)
{
	sfx_play(SOUND_MOB_HURT_VOICE, sfx_pick(&sfx_player_hurt), pitch_percent(1.0f + (sound_unit() - sound_unit()) * 0.2f), 100, SOUND_CATEGORY_PLAYERS);
}

/* EntityLivingBase.fall: game.neutral.hurt.fall.big for a fall costing more than 4, small otherwise, at volume 1 and pitch 1. A mob kind below 0 is the player; the others are heard from where they land. */
void sound_play_fall(int big, int mob_kind, f32 x, f32 y, f32 z)
{
	f32 gain = 1.0f, pan = 0.0f;
	if (mob_kind >= 0 && !mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_BOWHIT_VOICE, sfx_pick(big ? &sfx_fall_big : &sfx_fall_small), 100, (int)(100.0f * gain), mob_kind >= 0 ? mob_category(mob_kind) : SOUND_CATEGORY_PLAYERS, pan);
}

/* TileEntityChest: random.chestopen or random.chestclosed at volume 0.5, pitch r * 0.1 + 0.9. */
void sound_play_chest(int open)
{
	sfx_play(SOUND_HIT_VOICE, sfx_pick(open ? &sfx_chest_open : &sfx_chest_close), pitch_percent(0.9f + sound_unit() * 0.1f), 50, SOUND_CATEGORY_BLOCKS);
}

/* Drinking: random.drink, the same cadence as eating. */
void sound_play_swallow(void)
{
	sfx_play(SOUND_HIT_VOICE, sfx_pick(&sfx_drink), pitch_percent(1.0f + (sound_unit() - sound_unit()) * 0.2f), 50, SOUND_CATEGORY_PLAYERS);
}

/* Finishing a meal: random.burp at volume 0.5, pitch r * 0.1 + 0.9. */
void sound_play_burp(void)
{
	sfx_play(SOUND_HIT_VOICE, sfx_pick(&sfx_burp), pitch_percent(0.9f + sound_unit() * 0.1f), 50, SOUND_CATEGORY_PLAYERS);
}

/* A tool or armour piece that wore out: random.break at volume 0.8, pitch 0.8 + r * 0.4. */
/* random.anvil_use and random.anvil_break, the anvil's level events */
void sound_play_anvil(int broke)
{
	sfx_play(SOUND_HIT_VOICE, sfx_pick(broke ? &sfx_anvil_break : &sfx_anvil_use), pitch_percent(0.9f + sound_unit() * 0.1f), 70, SOUND_CATEGORY_BLOCKS);
}

void sound_play_item_break(void)
{
	sfx_play(SOUND_BREAK_VOICE, sfx_pick(&sfx_itembreak), pitch_percent(0.8f + sound_unit() * 0.4f), 80, SOUND_CATEGORY_PLAYERS);
}

/* creeper.primed is random.fuse at volume 1, pitch 0.5. */
void sound_play_primed_at(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_SWIM_VOICE, sfx_pick(&sfx_fuse), 50, (int)(100.0f * gain), mob_category(MOB_CREEPER), pan);
}

/* ItemFlintAndSteel: fire.ignite at volume 1, pitch 0.8 + 0.4 r. */
void sound_play_ignite(void)
{
	sfx_play(SOUND_BREAK_VOICE, sfx_pick(&sfx_ignite), pitch_percent(0.8f + sound_unit() * 0.4f), 100, SOUND_CATEGORY_BLOCKS);
}

/* BlockFire.randomDisplayTick: fire.fire at volume 1 + r and pitch 0.3 + 0.7 r. */
void sound_play_fire(void)
{
	f32 volume = 1.0f + sound_unit();
	sfx_play(SOUND_WATER_VOICE, sfx_pick(&sfx_fire), pitch_percent(0.3f + sound_unit() * 0.7f), (int)(volume * 80.0f), SOUND_CATEGORY_AMBIENT);
}

/* Vanilla pitch of a living sound: 1 plus the difference of two uniform draws times 0.2. */
static u32 mob_pitch_percent(void)
{
	return (u32)(100 + ((int)(sound_random() % 100u) - (int)(sound_random() % 100u)) / 5);
}

/* Vanilla getSoundVolume of the mobs that override it: wolves and cats 0.4, horses 0.8, bats 0.1, ghasts 10 and dragons 5. A volume above 1 reaches 16 blocks per unit, capped at 64 here. */
static f32 mob_default_volume(int mob_kind)
{
	switch (mob_kind) {
	case MOB_WOLF: case MOB_OCELOT: return 0.4f;
	case MOB_HORSE: case SOUND_KIND_DONKEY: case SOUND_KIND_SKELETON_HORSE: case SOUND_KIND_ZOMBIE_HORSE: return 0.8f;
	case MOB_BAT: return 0.1f;
	case MOB_GHAST: return 10.0f;
	case MOB_ENDER_DRAGON: return 5.0f;
	default: return 1.0f;
	}
}

/* Distance and direction of a mob from the listener: a volume of 1 falls to nothing at 16 blocks as the vanilla sound attenuation, a louder one carries farther. Returns 0 when it is out of hearing. */
static int mob_sound_mix(f32 x, f32 y, f32 z, f32 volume, f32 *gain, f32 *pan)
{
	f32 dx = x - player_x, dy = y - player_y, dz = z - player_z, d = sqrtf(dx * dx + dy * dy + dz * dz);
	f32 range = volume > 1.0f ? 16.0f * volume : 16.0f;
	if (range > 64.0f) range = 64.0f;
	if (d >= range) return 0;
	*gain = (1.0f - d / range) * (volume > 1.0f ? 1.0f : volume);
	*pan = d > 0.5f ? (dx * cosf(yaw) - dz * sinf(yaw)) / d : 0.0f;
	return 1;
}

static const int mob_event_voices[SOUND_MOB_EVENT_COUNT] = { SOUND_MOB_AMBIENT_VOICE, SOUND_MOB_HURT_VOICE, SOUND_MOB_DEATH_VOICE, SOUND_STEP_VOICE, SOUND_MOB_ATTACK_VOICE, SOUND_MOB_ATTACK_VOICE, SOUND_MOB_HURT_VOICE, SOUND_MOB_DEATH_VOICE, SOUND_MOB_ATTACK_VOICE, SOUND_STEP_VOICE };
static const int mob_event_volumes[SOUND_MOB_EVENT_COUNT] = { MOB_AMBIENT_VOLUME, MOB_HURT_VOLUME, MOB_DEATH_VOLUME, MOB_STEP_VOLUME, MOB_ATTACK_VOLUME, MOB_ATTACK_VOLUME, MOB_HURT_VOLUME, MOB_DEATH_VOLUME, MOB_ATTACK_VOLUME, MOB_STEP_VOLUME };

/*
 * A mob kind's clips are opened and decoded by the sound thread, one after another, starting when a mob of the kind spawns.
 * Until a clip has loaded the kind is simply silent. The kinds least recently heard are dropped again when the mob
 * clips hold more than MOB_PCM_BUDGET bytes of MEM2, so a world with every kind of mob in it cannot grow without bound.
 */
#define MOB_PCM_BUDGET (3u * 1024u * 1024u)
enum { MOB_SND_NONE, MOB_SND_LOADING, MOB_SND_READY };
static u8 mob_sounds_state[SOUND_KINDS];
static u8 mob_load_event[SOUND_KINDS], mob_load_variant[SOUND_KINDS];
static u8 mob_load_queue[SOUND_KINDS];
static int mob_load_queued;
static u32 mob_kind_bytes[SOUND_KINDS];
static u32 mob_last_used[SOUND_KINDS];
static u32 mob_use_clock;
static u32 mob_pcm_bytes;

static void sfx_free_set(SfxSet *set)
{
	int n;
	for (n = 0; n < set->count; ++n) {
		sound_stop_pcm(set->clip[n].pcm); /* a playing clip would read freed memory */
		mem2_free(set->clip[n].pcm);
		set->clip[n].pcm = NULL;
	}
	set->count = 0;
}

static void mob_sounds_unload(int kind)
{
	int e;
	for (e = 0; e < SOUND_MOB_EVENT_COUNT; ++e) sfx_free_set(&sfx_mob[kind][e]);
	mob_pcm_bytes -= mob_kind_bytes[kind];
	mob_kind_bytes[kind] = 0;
	mob_sounds_state[kind] = MOB_SND_NONE;
}

/* Queues a kind for loading, first dropping the least recently heard kinds if the budget is spent. */
void sound_mob_prefetch(int kind)
{
	int v;
	if (!sound_ready || kind < 0 || kind >= SOUND_KINDS) return;
	mob_last_used[kind] = ++mob_use_clock;
	if (mob_sounds_state[kind] != MOB_SND_NONE) return;
	while (mob_pcm_bytes > MOB_PCM_BUDGET) {
		int oldest = -1;
		for (v = 0; v < SOUND_KINDS; ++v) {
			if (mob_sounds_state[v] == MOB_SND_READY && v != kind && (oldest < 0 || mob_last_used[v] < mob_last_used[oldest])) oldest = v;
		}
		if (oldest < 0) break;
		mob_sounds_unload(oldest);
	}
	mob_sounds_state[kind] = MOB_SND_LOADING;
	mob_load_event[kind] = 0;
	mob_load_variant[kind] = 1;
	mob_load_queue[mob_load_queued++] = (u8)kind;
}

/*
 * The clip being loaded. The state says whose it is: the sound thread works in OPEN, DECODE and DROP, and leaves OPENED, DECODED or
 * FAILED for the game, which reserves the memory and files the clip away.
 */
enum { CLIP_IDLE, CLIP_OPEN, CLIP_OPENED, CLIP_DECODE, CLIP_DROP, CLIP_DECODED, CLIP_FAILED };
static struct {
	volatile int state;
	char path[96];
	stb_vorbis *vorbis; /* the thread's */
	short *pcm;
	u32 frames, done;
	int channels, rate;
} mob_job;

#define MOB_DECODE_SLICE_FRAMES 1024 /* the music gets its turn between slices */

static void clip_hand_over(int state)
{
	compiler_barrier();
	mob_job.state = state;
}

/* Sound thread. Closes the clip's file and gives the job back. */
static void clip_close(int state)
{
	if (mob_job.vorbis) stb_vorbis_close(mob_job.vorbis);
	mob_job.vorbis = NULL;
	clip_hand_over(state);
}

/* Sound thread. One step of the clip: opening it, or a slice of decoding. Returns 0 when there is nothing to do. */
static int clip_work(void)
{
	stb_vorbis_info info;
	u32 want;
	int error = 0, got;
	switch (mob_job.state) {
	case CLIP_OPEN:
		mob_job.done = mob_job.frames = 0;
		mob_job.vorbis = stb_vorbis_open_filename(mob_job.path, &error, NULL);
		if (mob_job.vorbis) {
			info = stb_vorbis_get_info(mob_job.vorbis);
			mob_job.channels = info.channels;
			mob_job.rate = (int)info.sample_rate;
			mob_job.frames = stb_vorbis_stream_length_in_samples(mob_job.vorbis);
		}
		if (mob_job.frames == 0 || mob_job.channels < 1 || mob_job.channels > 2 || mob_job.rate < 1) clip_close(CLIP_FAILED);
		else clip_hand_over(CLIP_OPENED);
		return 1;
	case CLIP_DECODE:
		want = mob_job.frames - mob_job.done;
		if (want > MOB_DECODE_SLICE_FRAMES) want = MOB_DECODE_SLICE_FRAMES;
		got = want ? stb_vorbis_get_samples_short_interleaved(mob_job.vorbis, mob_job.channels, mob_job.pcm + (size_t)mob_job.done * (u32)mob_job.channels, (int)(want * (u32)mob_job.channels)) : 0;
		if (got > 0) {
			mob_job.done += (u32)got;
			return 1;
		}
		mob_job.frames = mob_job.done; /* all of it, or the file ended early */
		if (mob_job.frames) DCFlushRange(mob_job.pcm, mob_job.frames * (u32)mob_job.channels * 2u);
		clip_close(CLIP_DECODED);
		return 1;
	case CLIP_DROP:
		clip_close(CLIP_FAILED);
		return 1;
	default:
		return 0;
	}
}

/* One piece of the thread's work. Music first: it is the one that must not run dry. */
static int sound_thread_step(void)
{
	return music_work() || clip_work();
}

static void *sound_thread_main(void *unused)
{
	(void)unused;
	while (!sound_quit) {
		LWP_SemWait(sound_wake);
		while (!sound_quit && sound_thread_step()) {}
	}
	music_release_source();
	if (mob_job.vorbis) clip_close(CLIP_FAILED);
	return NULL;
}

/* Before the program ends: lets the sound thread finish its step and close its files, so nothing is reading the card any more. */
void sound_shutdown(void)
{
	if (!sound_threaded) return;
	ASND_StopVoice(SOUND_MUSIC_VOICE);
	sound_quit = 1;
	LWP_SemPost(sound_wake);
	LWP_JoinThread(sound_thread, NULL);
	sound_threaded = 0;
	sound_ready = 0;
}

/* Once, after the clips that are loaded at startup. */
static void start_sound_thread(void)
{
	if (LWP_SemInit(&sound_wake, 0, 1) < 0) return;
	LWP_SetThreadPriority(LWP_GetSelf(), GAME_THREAD_PRIORITY);
	sound_threaded = LWP_CreateThread(&sound_thread, sound_thread_main, NULL, sound_thread_stack, sizeof sound_thread_stack, SOUND_THREAD_PRIORITY) >= 0;
}

/* Moves the loading of the kind at the head of the queue on, whenever the sound thread has given the job back. */
static void mob_load_step(void)
{
	const int state = mob_job.state;
	int kind, e, v;
	SfxSet *set;
	if (mob_load_queued <= 0 || state == CLIP_OPEN || state == CLIP_DECODE || state == CLIP_DROP) return;
	if (state == CLIP_OPENED) {
		mob_job.pcm = mem2_alloc(mob_job.frames * (u32)mob_job.channels * 2u);
		clip_hand_over(mob_job.pcm ? CLIP_DECODE : CLIP_DROP);
		return;
	}
	kind = mob_load_queue[0];
	e = mob_load_event[kind];
	v = mob_load_variant[kind];
	set = &sfx_mob[kind][e];
	mob_job.state = CLIP_IDLE;
	if (state == CLIP_IDLE) {
		if (v <= MOB_SFX_VARIANTS) {
			snprintf(mob_job.path, sizeof mob_job.path, SFX_DIRECTORY "/mob/%s/%s%d.ogg", mob_sound_names[kind], mob_sound_events[e], v);
			clip_hand_over(CLIP_OPEN);
			return;
		}
	} else if (state == CLIP_DECODED) {
		if (mob_job.frames > 0) {
			SfxClip *clip = &set->clip[set->count];
			u32 bytes = mob_job.frames * (u32)mob_job.channels * 2u;
			clip->pcm = mob_job.pcm;
			clip->frames = mob_job.frames;
			clip->rate = (u32)mob_job.rate;
			clip->stereo = mob_job.channels == 2;
			mob_job.pcm = NULL;
			++set->count;
			mob_kind_bytes[kind] += bytes;
			mob_pcm_bytes += bytes;
			mob_load_variant[kind] = (u8)(v + 1);
			if (v + 1 <= MOB_SFX_VARIANTS) return;
		} else {
			mem2_free(mob_job.pcm);
			mob_job.pcm = NULL;
		}
	}
	/* this event is finished (no more variants, or the file is missing): move to the next */
	mob_load_variant[kind] = 1;
	mob_load_event[kind] = (u8)(e + 1);
	if (e + 1 >= SOUND_MOB_EVENT_COUNT) {
		mob_sounds_state[kind] = MOB_SND_READY;
		memmove(mob_load_queue, mob_load_queue + 1, (size_t)(--mob_load_queued));
	}
}

static const SfxClip *mob_clip(int kind, int event)
{
	if (kind < 0 || kind >= SOUND_KINDS) return NULL;
	sound_mob_prefetch(kind);
	return sfx_pick(&sfx_mob[kind][event]);
}

void sound_play_mob_ex(int mob_kind, MobSoundEvent event, f32 x, f32 y, f32 z, f32 volume, int child)
{
	f32 gain, pan;
	u32 pitch = mob_pitch_percent();
	if (mob_kind < 0 || mob_kind >= SOUND_KINDS || event < 0 || event >= SOUND_MOB_EVENT_COUNT) return;
	if (volume <= 0.0f) volume = mob_default_volume(mob_kind);
	if (!mob_sound_mix(x, y, z, volume, &gain, &pan)) return;
	if (child) pitch += 50; /* EntityLiving.getSoundPitch: a baby's pitch is 1.5 instead of 1 */
	sfx_play_pan(mob_event_voices[event], mob_clip(mob_kind, event), pitch, (int)(mob_event_volumes[event] * gain), mob_category(mob_kind), pan);
}

void sound_play_mob_at(int mob_kind, MobSoundEvent event, f32 x, f32 y, f32 z)
{
	sound_play_mob_ex(mob_kind, event, x, y, z, mob_default_volume(mob_kind), 0);
}

void sound_play_mob(int mob_kind, MobSoundEvent event)
{
	if (mob_kind < 0 || mob_kind >= SOUND_KINDS || event < 0 || event >= SOUND_MOB_EVENT_COUNT) return;
	sfx_play(mob_event_voices[event], mob_clip(mob_kind, event), 100, mob_event_volumes[event],
		mob_category(mob_kind));
}

void sound_play_bow(f32 pitch)
{
	sfx_play(SOUND_BOW_VOICE, sfx_pick(&sfx_bow), (u32)(pitch * 100.0f), BOW_VOLUME, SOUND_CATEGORY_PLAYERS);
}

void sound_play_explosion(void)
{
	sfx_play(SOUND_EXPLOSION_VOICE, sfx_pick(&sfx_explode), 100, EXPLOSION_VOLUME, SOUND_CATEGORY_BLOCKS);
}

/* Explosion.doExplosionB: random.explode at volume 4, so heard four chunks off, at a pitch of 0.7 give or take a fifth. */
void sound_play_explosion_at(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	u32 pitch;
	if (!mob_sound_mix(x, y, z, 4.0f, &gain, &pan)) return;
	pitch = 56u + (sound_random() % 15u) + (sound_random() % 15u);
	sfx_play_pan(SOUND_EXPLOSION_VOICE, sfx_pick(&sfx_explode), pitch, (int)(EXPLOSION_VOLUME * gain), SOUND_CATEGORY_BLOCKS, pan);
}

void sound_play_bowhit(void)
{
	sfx_play(SOUND_BOWHIT_VOICE, sfx_pick(&sfx_bowhit), (u32)(100.0f * 1.2f / (0.9f + 0.2f * (f32)(sound_random() % 100u) / 100.0f)), BOW_VOLUME, SOUND_CATEGORY_PLAYERS);
}

void sound_play_mob_step_at(int mob_kind, int block, f32 x, f32 y, f32 z)
{
	const SfxClip *clip;
	f32 gain, pan;
	f32 loud = mob_kind == MOB_IRON_GOLEM ? 100.0f / (f32)MOB_STEP_VOLUME : 1.0f; /* the golem's walk plays at volume 1, other steps at 0.15 */
	if (mob_kind < 0 || mob_kind >= SOUND_KINDS || !mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	clip = mob_clip(mob_kind, SOUND_MOB_STEP);
	if (!clip) {
		sound_play_step(block);
		return;
	}
	sfx_play_pan(SOUND_STEP_VOICE, clip, mob_pitch_percent(), (int)(MOB_STEP_VOLUME * loud * gain), mob_category(mob_kind), pan);
}

void sound_play_mob_step(int mob_kind, int block)
{
	const SfxClip *clip;
	if (mob_kind < 0 || mob_kind >= SOUND_KINDS) return;
	clip = mob_clip(mob_kind, SOUND_MOB_STEP);
	if (!clip) {
		sound_play_step(block);
		return;
	}
	sfx_play(SOUND_STEP_VOICE, clip, 100, MOB_STEP_VOLUME, mob_category(mob_kind));
}

/* Stops the music voice and closes the stream, without changing which music is wanted. */
static void music_halt(void)
{
	if (sound_ready) ASND_StopVoice(SOUND_MUSIC_VOICE);
	if (music_state != TRACK_IDLE) music_cancel = 1;
	music_next_start = 0;
}

/* Switches to another music list. Asking for the list that is already wanted does nothing, so repeated calls never restart a track. */
static void music_request(int kind, const char *const *files, int count)
{
	if (music_wanted == kind) return;
	music_halt();
	music_wanted = kind;
	music_files = files;
	music_file_count = count;
	music_last_index = -1;
}

/* The jukebox: the disc replaces whatever music was wanted and plays once from the start, then that music comes back. */
static const char *const record_names[12] = { "11", "13", "blocks", "cat", "chirp", "far", "mall", "mellohi", "stal", "strad", "wait", "ward" };
static char record_path[96];
static const char *record_files[1] = { record_path };
static int music_before_record;

void music_play_record(int index)
{
	if (index < 0 || index > 11) return;
	if (music_wanted != MUSIC_RECORD) music_before_record = music_wanted;
	music_halt();
	snprintf(record_path, sizeof record_path, MUSIC_DIRECTORY "/records/%s.ogg", record_names[index]);
	music_wanted = MUSIC_RECORD;
	music_files = record_files;
	music_file_count = 1;
	music_last_index = -1;
	music_next_start = 0;
}

void music_stop_record(void)
{
	int before = music_before_record;
	if (music_wanted != MUSIC_RECORD) return;
	music_halt();
	music_wanted = MUSIC_NONE;
	if (before == MUSIC_SURVIVAL) music_play_game(1);
	else if (before == MUSIC_CREATIVE) music_play_game(0);
	else if (before == MUSIC_MENU) music_play_menu();
	if (before == MUSIC_SURVIVAL || before == MUSIC_CREATIVE) music_next_start = gettime() + millisecs_to_ticks(GAME_MUSIC_GAP_MIN_MS + sound_random() % GAME_MUSIC_GAP_RANGE_MS);
}

/* Requests menu music. Playback starts from sound_update(). */
void music_play_menu(void)
{
	music_request(MUSIC_MENU, menu_music_files, MENU_MUSIC_COUNT);
}

/* Requests in-game music: survival or creative. Playback starts from sound_update() once the world is not loading. */
void music_play_game(int survival)
{
	if (survival) music_request(MUSIC_SURVIVAL, survival_music_files, SURVIVAL_MUSIC_COUNT);
	else music_request(MUSIC_CREATIVE, creative_music_files, CREATIVE_MUSIC_COUNT);
}

void music_stop(void)
{
	music_wanted = MUSIC_NONE;
	music_halt();
}
