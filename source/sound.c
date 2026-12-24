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
#define NETHER_MUSIC_GAP_MIN_MS 60000 /* MusicTicker.MusicType.NETHER: 1200 to 3600 ticks */
#define NETHER_MUSIC_GAP_RANGE_MS 120000
#define END_MUSIC_GAP_MIN_MS 300000 /* MusicType.END: 6000 to 24000 ticks */
#define END_MUSIC_GAP_RANGE_MS 900000
/* What volume 1 of the game is here. Mobs, doors, arrows and the rest once played at half of it beside the blocks, and were lost under the music. */
#define FULL_VOLUME 200
#define CLICK_VOLUME 160
#define BREAK_VOLUME FULL_VOLUME
#define STEP_VOLUME 60
#define BREAK_PITCH_PERCENT 80 /* Minecraft digs at 0.8 times the normal pitch */
#define HIT_VOLUME 50
#define HIT_PITCH_PERCENT 50 /* Minecraft plays the mining hit at half pitch */
#define SPLASH_VOLUME 110
#define SWIM_VOLUME 90
#define SFX_VARIANTS 9
#define MOB_SFX_VARIANTS 4 /* the first four of each vanilla clip list, which is all of most */
#define SFX_DIRECTORY WORLD_DIRECTORY "/sounds"
#define BOW_VOLUME 170
#define MOB_AMBIENT_VOLUME 170
#define MOB_HURT_VOLUME FULL_VOLUME
#define MOB_DEATH_VOLUME FULL_VOLUME
#define MOB_ATTACK_VOLUME FULL_VOLUME
#define EXPLOSION_VOLUME 250
#define MOB_STEP_VOLUME 38 /* vanilla mob playStepSound volume 0.15 */
#define MUSIC_NONE 0
#define MUSIC_MENU 1
#define MUSIC_SURVIVAL 2
#define MUSIC_CREATIVE 3
#define MUSIC_RECORD 4
#define MUSIC_NETHER 5
#define MUSIC_END 6
#define MUSIC_BOSS 7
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

/* The Nether's own, music.game.nether. */
static const char *const nether_music_files[] = {
	MUSIC_DIRECTORY "/nether/nether1.ogg",
	MUSIC_DIRECTORY "/nether/nether2.ogg",
	MUSIC_DIRECTORY "/nether/nether3.ogg",
	MUSIC_DIRECTORY "/nether/nether4.ogg",
};
#define NETHER_MUSIC_COUNT ((int)(sizeof(nether_music_files) / sizeof(nether_music_files[0])))

/* music.game.end, and music.game.end.dragon for as long as it lives: that one goes round without a pause. */
static const char *const end_music_files[1] = { MUSIC_DIRECTORY "/end/end.ogg" }, *const boss_music_files[1] = { MUSIC_DIRECTORY "/end/boss.ogg" };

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
	if (music_wanted == MUSIC_NETHER) gap_ms = NETHER_MUSIC_GAP_MIN_MS + sound_random() % NETHER_MUSIC_GAP_RANGE_MS;
	if (music_wanted == MUSIC_END) gap_ms = END_MUSIC_GAP_MIN_MS + sound_random() % END_MUSIC_GAP_RANGE_MS;
	if (music_wanted == MUSIC_BOSS && music_written) gap_ms = 0; /* unless nothing came of it: a missing file is not asked for every frame */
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

static f32 record_gain = 1.0f;

static int music_volume(void)
{
	return music_wanted == MUSIC_RECORD ? (int)(MUSIC_VOLUME * record_gain) : MUSIC_VOLUME;
}

void music_record_gain(f32 gain)
{
	record_gain = gain < 0.0f ? 0.0f : gain > 1.0f ? 1.0f : gain;
	if (music_wanted != MUSIC_RECORD || voice_base_volume[SOUND_MUSIC_VOICE] == music_volume()) return;
	voice_base_volume[SOUND_MUSIC_VOICE] = (u8)music_volume();
	update_voice_volume(SOUND_MUSIC_VOICE);
}

/* Hands decoded chunks to the voice. A voice that ran dry, or has not begun, starts once a few chunks are there: libasnd stops a voice with nothing queued. */
static void music_feed_voice(void)
{
	const int ended = music_state == TRACK_ENDED;
	u32 ready = music_written - music_read;
	if (ASND_StatusVoice(SOUND_MUSIC_VOICE) == SND_UNUSED) {
		const int volume = scaled_volume(music_volume(), music_category());
		if (!ready && ended) { /* played to the end, or the file could not be opened */
			music_state = TRACK_IDLE;
			music_wait();
			return;
		}
		if (ready < MUSIC_PREFILL && !ended) return;
		ASND_SetVoice(SOUND_MUSIC_VOICE, VOICE_STEREO_16BIT, (s32)music_rate, 0, music_chunk(music_read), music_frames[music_read % MUSIC_RING] * 4, volume, volume, NULL);
		voice_base_volume[SOUND_MUSIC_VOICE] = (u8)music_volume();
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
/*
 * One decoded sound. All of them are mono and kept as IMA ADPCM, four bits a sample: as plain samples at the mixer's 48 kHz the clips took
 * 14 MB, and the mobs' share was so tight that those near the player kept throwing out each other's. A voice unpacks its clip as it plays.
 */
typedef struct {
	u8 *data;
	u32 frames;
	u32 rate;
} SfxClip;

typedef struct { int value, step; } Adpcm;

static const s16 adpcm_steps[89] = {
	7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
	337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
	5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767 };
static const s8 adpcm_turn[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

static inline int adpcm_next(Adpcm *a, int code)
{
	const int step = adpcm_steps[a->step];
	int move = step >> 3;
	if (code & 4) move += step;
	if (code & 2) move += step >> 1;
	if (code & 1) move += step >> 2;
	a->value += code & 8 ? -move : move;
	if (a->value > 32767) a->value = 32767;
	else if (a->value < -32768) a->value = -32768;
	a->step += adpcm_turn[code & 7];
	if (a->step < 0) a->step = 0;
	else if (a->step > 88) a->step = 88;
	return a->value;
}

/* Packs count samples of a clip from sample at on. The channels are mixed into one. */
static void adpcm_pack(Adpcm *a, u8 *data, u32 at, const s16 *in, u32 count, int channels)
{
	for (; count--; ++at, in += channels) {
		const int want = channels == 2 ? (in[0] + in[1]) >> 1 : in[0];
		int step = adpcm_steps[a->step], off = want - a->value, code = 0;
		if (off < 0) {
			code = 8;
			off = -off;
		}
		if (off >= step) { code |= 4; off -= step; }
		step >>= 1;
		if (off >= step) { code |= 2; off -= step; }
		step >>= 1;
		if (off >= step) code |= 1;
		adpcm_next(a, code);
		data[at >> 1] = (u8)(at & 1 ? (data[at >> 1] & 15) | code << 4 : code);
	}
}

static void adpcm_unpack(Adpcm *a, const u8 *data, u32 at, s16 *out, u32 count)
{
	for (; count--; ++at) *out++ = (s16)adpcm_next(a, data[at >> 1] >> (at & 1 ? 4 : 0) & 15);
}

static u32 clip_bytes(u32 frames) { return (frames + 1) / 2; }

/* The numbered variants of one material. Each play picks one at random. */
typedef struct {
	SfxClip clip[SFX_VARIANTS];
	int count;
} SfxSet;

/* Sound materials as in Minecraft 1.7.10. The names match the folders in sd:/wii-blocks/sounds/. */
enum { MAT_CLOTH, MAT_GRASS, MAT_GRAVEL, MAT_SAND, MAT_SNOW, MAT_STONE, MAT_WOOD, MAT_GLASS, MAT_LADDER, MAT_COUNT, MAT_METAL = MAT_COUNT, MAT_ANVIL };
static const char *const material_names[MAT_COUNT] = {"cloth", "grass", "gravel", "sand", "snow", "stone", "wood", "glass", "ladder"};
static SfxClip sfx_click;
static SfxSet sfx_anvil;
static SfxSet sfx_anvil_use, sfx_anvil_break;
static SfxSet sfx_dig[MAT_COUNT];
static SfxSet sfx_step[MAT_COUNT];
/* Liquid clips, one set each. Names match sd:/wii-blocks/sounds/liquid/. */
static SfxSet sfx_splash, sfx_bite;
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
static SfxSet sfx_piston_out, sfx_piston_in, sfx_door_open, sfx_door_close, sfx_levelup, sfx_note[5], sfx_cave, sfx_player_hurt, sfx_fall_big, sfx_fall_small, sfx_eat, sfx_burp, sfx_itembreak, sfx_chest_open, sfx_chest_close, sfx_drink, sfx_rain, sfx_thunder, sfx_minecart, sfx_minecart_inside;
/* Arrow clips from sounds/random/. random.bow is one file, random.bowhit has four variants. */
static SfxSet sfx_bow;
static SfxSet sfx_bowhit;
static SfxSet sfx_explode;
static SfxSet sfx_mob[SOUND_KINDS][SOUND_MOB_EVENT_COUNT];
static const char *const mob_sound_names[SOUND_KINDS] = {
	"pig", "cow", "sheep", "chicken", "zombie", "skeleton", "creeper", "spider", "wolf", "ocelot", "enderman", "cave_spider", "silverfish", "zombie_pigman", "squid", "mooshroom", "bat", "slime", "magma_cube", "ghast", "blaze", "snow_golem", "villager", "iron_golem", "horse", "witch", "giant", "wither", "ender_dragon", "ender_crystal", "donkey", "skeleton_horse", "zombie_horse", "firework", "portal" };
static const char *const mob_sound_events[SOUND_MOB_EVENT_COUNT] = { "ambient", "hurt", "death", "step", "attack", "special", "hurt_big", "death_big", "special_big", "gallop", "wood", "breathe" };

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

/* Decodes one Ogg file into RAM, a slice at a time: whole, the longer ones took a few MB of heap while they were packed, and were missing for good when it was not there. Returns 1 on success. Done at startup, never during play. */
static int sfx_load_clip(const char *path, SfxClip *clip)
{
	static short slice[1024 * 2];
	Adpcm pack = { 0, 0 };
	int error = 0, got;
	u32 frames, done = 0;
	stb_vorbis_info info;
	stb_vorbis *file = stb_vorbis_open_filename(path, &error, NULL);
	if (!file) return 0;
	info = stb_vorbis_get_info(file);
	frames = stb_vorbis_stream_length_in_samples(file);
	/* The clips live in MEM2: the 24 MB of MEM1 is nearly all taken by the world's chunk array and the GX FIFO, and sound there starved the heap. */
	clip->data = NULL;
	if (frames && info.channels >= 1 && info.channels <= 2 && info.sample_rate) {
		clip->data = mem2_alloc(clip_bytes(frames));
		if (!clip->data) clip->data = memalign(32, clip_bytes(frames));
	}
	while (clip->data && done < frames) {
		const u32 want = frames - done < 1024 ? frames - done : 1024;
		got = stb_vorbis_get_samples_short_interleaved(file, info.channels, slice, (int)(want * (u32)info.channels));
		if (got <= 0) break;
		adpcm_pack(&pack, clip->data, done, slice, (u32)got, info.channels);
		done += (u32)got;
	}
	stb_vorbis_close(file);
	if (!clip->data) return 0;
	clip->frames = done;
	clip->rate = info.sample_rate;
	return done > 0;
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
	switch (block) {
	case BLOCK_IRON_DOOR: case BLOCK_IRON_BARS: case BLOCK_RAIL: case BLOCK_POWERED_RAIL: case BLOCK_DETECTOR_RAIL: case BLOCK_ACTIVATOR_RAIL:
		return MAT_METAL;
	case BLOCK_NETHER_WART_CROP: case BLOCK_BED:
		return MAT_STONE;
	case BLOCK_END_PORTAL_FRAME:
		return MAT_GLASS;
	case BLOCK_PUMPKIN_STEM: case BLOCK_MELON_STEM: case BLOCK_REDSTONE_TORCH_ON: case BLOCK_REDSTONE_TORCH_OFF: case BLOCK_LEVER: case BLOCK_WOOD_BUTTON:
	case BLOCK_WOOD_PLATE: case BLOCK_GOLD_PLATE: case BLOCK_IRON_PLATE: case BLOCK_REPEATER_ON: case BLOCK_REPEATER_OFF: case BLOCK_COMPARATOR_ON: case BLOCK_COMPARATOR_OFF:
	case BLOCK_HOPPER: case BLOCK_DAYLIGHT_SENSOR: case BLOCK_TRAPPED_CHEST:
		return MAT_WOOD;
	default: break;
	}
	if (block == BLOCK_GRASS || block == BLOCK_SNOWY_GRASS || block == BLOCK_MYCELIUM || block == BLOCK_LEAVES ||
		(block >= BLOCK_BIRCH_LEAVES && block <= BLOCK_DARK_OAK_LEAVES) ||
		(block >= BLOCK_TALL_GRASS && block <= BLOCK_OXEYE_DAISY) ||
		(block >= BLOCK_VINE && block <= BLOCK_VINE_SOUTH) ||
		block == BLOCK_SPONGE || block == BLOCK_TNT || block == BLOCK_HAY_BLOCK || block == BLOCK_LILY_PAD)
		return MAT_GRASS;
	if (block == BLOCK_DIRT || block == BLOCK_GRAVEL || block == BLOCK_PODZOL || block == BLOCK_CLAY || block == BLOCK_FARMLAND)
		return MAT_GRAVEL;
	if (block == BLOCK_WHEAT || block == BLOCK_CARROTS || block == BLOCK_POTATOES)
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
	if (block == BLOCK_ICE || block == BLOCK_NETHER_PORTAL || block == BLOCK_PACKED_ICE || block == BLOCK_GLOWSTONE || block == BLOCK_GLASS || block == BLOCK_GLASS_PANE || block == BLOCK_REDSTONE_LAMP_OFF || block == BLOCK_REDSTONE_LAMP_ON)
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
		block == BLOCK_OAK_DOOR || block == BLOCK_TRAPDOOR || block == BLOCK_FENCE_GATE || block == BLOCK_SIGN_STANDING || block == BLOCK_SIGN_WALL ||
		(block >= BLOCK_TORCH && block <= BLOCK_TORCH_SOUTH) ||
		block == BLOCK_CRAFTING_TABLE || block == BLOCK_CHEST || block == BLOCK_OAK_FENCE || block == BLOCK_BOOKSHELF || block == BLOCK_PUMPKIN || block == BLOCK_MELON ||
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
#define SOUND_POOL_FIRST 1
#define SOUND_DEDUPE_MS 40
typedef struct { u64 started, ends; const void *clip; u8 priority; } VoiceInfo;
static VoiceInfo voice_info[MAX_SND_VOICES];
static const void *recent_clip[8];
static u64 recent_time[8];
static int recent_next;

/*
 * What a voice plays from. The mixer takes 1024 frames of output at a time, which is up to 2560 of a clip at the highest pitch, and asks for more
 * from its interrupt when one of the two pieces is used up. A piece takes about 50 us to unpack.
 */
#define VOICE_PIECE 3072
typedef struct { const u8 *data; u32 frames, at; Adpcm unpack; int piece; } VoiceStream;
static VoiceStream voice_stream[MAX_SND_VOICES];
static s16 (*voice_pieces)[2][VOICE_PIECE]; /* by voice */

/* Unpacks the next piece of a voice. Returns its size in bytes, 0 at the end. */
static int voice_unpack(int voice, s16 **piece)
{
	VoiceStream *s = &voice_stream[voice];
	u32 count = s->frames - s->at, padded;
	if (!count) return 0;
	if (count > VOICE_PIECE) count = VOICE_PIECE;
	*piece = voice_pieces[voice][s->piece];
	s->piece ^= 1;
	adpcm_unpack(&s->unpack, s->data, s->at, *piece, count);
	s->at += count;
	for (padded = count; padded & 15; ++padded) (*piece)[padded] = 0; /* the mixer reads whole cache lines */
	DCFlushRange(*piece, padded * 2);
	return (int)(padded * 2);
}

/*
 * From the audio interrupt, whenever a voice has nothing queued behind what it plays. The first call for a new sound comes while the mixer
 * still has it marked as new, and then it takes no second piece: the stream stays where it was until the next call.
 */
static void voice_more(s32 voice)
{
	s16 *piece;
	const VoiceStream before = voice_stream[voice];
	const int bytes = voice_unpack(voice, &piece);
	if (bytes && ASND_AddVoice(voice, piece, bytes) != SND_OK) voice_stream[voice] = before;
}

/* A voice with a callback is never given up by the mixer: it waits for more when its clip is over. */
static int voice_idle(int voice)
{
	const s32 status = ASND_StatusVoice(voice);
	return status != SND_WORKING || ticks_to_millisecs(gettime()) > voice_info[voice].ends;
}

static void voice_stop(int voice)
{
	ASND_StopVoice(voice);
	voice_info[voice].clip = NULL;
}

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
static void sound_stop_clip(const void *data)
{
	int v;
	for (v = SOUND_POOL_FIRST; v < MAX_SND_VOICES; ++v)
		if (voice_info[v].clip == data) voice_stop(v);
}

static void sfx_play_pan(int hint, const SfxClip *clip, u32 rate_percent, int volume, SoundCategory category, f32 pan)
{
	int voice = -1, v, priority = voice_priority(hint), i, bytes;
	const u64 now = ticks_to_millisecs(gettime());
	const u32 rate = clip ? clip->rate * rate_percent / 100 : 0;
	VoiceStream *s;
	s16 *piece;
	if (!sound_ready || !clip || !clip->data || !rate) return;
	for (i = 0; i < 8; ++i)
		if (recent_clip[i] == clip->data && now - recent_time[i] < SOUND_DEDUPE_MS) return;
	for (v = SOUND_POOL_FIRST; v < MAX_SND_VOICES && voice < 0; ++v)
		if (voice_idle(v)) voice = v;
	if (voice < 0) {
		int worst = -1;
		for (v = SOUND_POOL_FIRST; v < MAX_SND_VOICES; ++v)
			if (worst < 0 || voice_info[v].priority < voice_info[worst].priority || (voice_info[v].priority == voice_info[worst].priority && voice_info[v].started < voice_info[worst].started)) worst = v;
		if (voice_info[worst].priority > priority) return; /* everything playing outranks this */
		voice = worst;
	}
	voice_stop(voice); /* so that the interrupt leaves its stream alone */
	recent_clip[recent_next] = clip->data;
	recent_time[recent_next] = now;
	recent_next = (recent_next + 1) & 7;
	voice_info[voice].started = now;
	voice_info[voice].ends = now + (u64)clip->frames * 1000u / rate + 150u;
	voice_info[voice].clip = clip->data;
	voice_info[voice].priority = (u8)priority;
	s = &voice_stream[voice];
	*s = (VoiceStream){ .data = clip->data, .frames = clip->frames };
	bytes = voice_unpack(voice, &piece);
	voice_base_volume[voice] = (u8)volume;
	voice_category[voice] = category;
	ASND_SetVoice(voice, VOICE_MONO_16BIT, (s32)rate, 0, piece, bytes, scaled_volume((int)(volume * (pan > 0.0f ? 1.0f - 0.7f * pan : 1.0f)), category),
		scaled_volume((int)(volume * (pan < 0.0f ? 1.0f + 0.7f * pan : 1.0f)), category), voice_more);
}

/* Gives back the voices whose clips are over, so that the mixer skips them. */
static void voices_tidy(void)
{
	int v;
	for (v = SOUND_POOL_FIRST; v < MAX_SND_VOICES; ++v)
		if (voice_info[v].clip && voice_idle(v)) voice_stop(v);
}

static void start_sound_thread(void);

void sound_init(void)
{
	int i;
	music_buffer = mem2_alloc(MUSIC_RING * MUSIC_CHUNK_FRAMES * 4);
	if (!music_buffer) music_buffer = memalign(32, MUSIC_RING * MUSIC_CHUNK_FRAMES * 4);
	voice_pieces = mem2_alloc(MAX_SND_VOICES * sizeof *voice_pieces);
	if (!voice_pieces) voice_pieces = memalign(32, MAX_SND_VOICES * sizeof *voice_pieces);
	if (!music_buffer || !voice_pieces) return;
	ASND_Init();
	ASND_Pause(0);
	sfx_load_clip(SFX_DIRECTORY "/click.ogg", &sfx_click);
	for (i = 0; i < MAT_COUNT; ++i) {
		sfx_load_set(&sfx_dig[i], "dig", material_names[i]);
		sfx_load_set(&sfx_step[i], "step", material_names[i]);
	}
	sfx_load_set(&sfx_anvil, "random", "anvil");
	sfx_load_set(&sfx_anvil_use, "random", "anvil_use");
	sfx_load_set(&sfx_anvil_break, "random", "anvil_break");
	sfx_load_set(&sfx_splash, "liquid", "splash");
	sfx_load_set(&sfx_swim, "liquid", "swim");
	sfx_load_set(&sfx_bite, "random", "splash");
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
	sfx_load_set(&sfx_piston_out, "random", "piston_out");
	sfx_load_set(&sfx_piston_in, "random", "piston_in");
	sfx_load_set(&sfx_levelup, "random", "levelup");
	sfx_load_set(&sfx_note[0], "note", "harp");
	sfx_load_set(&sfx_note[1], "note", "bd");
	sfx_load_set(&sfx_note[2], "note", "snare");
	sfx_load_set(&sfx_note[3], "note", "hat");
	sfx_load_set(&sfx_note[4], "note", "bassattack");
	sfx_load_set(&sfx_cave, "ambient", "cave");
	sfx_load_set(&sfx_rain, "ambient", "rain");
	sfx_load_set(&sfx_thunder, "ambient", "thunder");
	sfx_load_set(&sfx_minecart, "random", "minecart");
	sfx_load_set(&sfx_minecart_inside, "random", "minecart_inside");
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

void sound_play_click(void)
{
	sfx_play(SOUND_EXPLOSION_VOICE, &sfx_click, 100, CLICK_VOLUME, SOUND_CATEGORY_MASTER);
}

void sound_play_click_at(f32 x, f32 y, f32 z, f32 volume, f32 pitch)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, volume, &gain, &pan)) return;
	sfx_play_pan(SOUND_BOWHIT_VOICE, &sfx_click, pitch_percent(pitch), (int)(FULL_VOLUME * gain), SOUND_CATEGORY_BLOCKS, pan);
}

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
	if (sound_ready) voices_tidy();
	if (sound_ready) mob_load_step(); /* also while the world loads: the sound thread only uses time the game leaves over, and a kind that waited for a quiet moment stayed silent on a walk */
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

/* The same for a block something else broke. */
void sound_play_break_at(int block, f32 x, f32 y, f32 z)
{
	const int type = material_for_block(block);
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_BREAK_VOICE, sfx_pick(dig_set(type)), (u32)(BREAK_PITCH_PERCENT * type_pitch(type)), (int)(BREAK_VOLUME * type_volume(type) * gain), SOUND_CATEGORY_BLOCKS, pan);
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
void sound_play_water_flow(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_WATER_VOICE, sfx_pick(&sfx_water), pitch_percent(0.5f + sound_unit()), (int)((120.0f + sound_unit() * 40.0f) * gain), SOUND_CATEGORY_AMBIENT, pan);
}

/* Plays one ambient lava sound, or a lava pop when pop is set. Called from the ambience module, not every frame. */
void sound_play_lava(int pop, f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_LAVA_VOICE, sfx_pick(pop ? &sfx_lavapop : &sfx_lava), pitch_percent(0.9f + sound_unit() * 0.15f), (int)((40.0f + sound_unit() * 40.0f) * gain), SOUND_CATEGORY_AMBIENT, pan);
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
	sfx_play(SOUND_SWIM_VOICE, sfx_pick(&sfx_fuse), 100, FULL_VOLUME, SOUND_CATEGORY_AMBIENT);
}

void sound_play_fuse_at(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_SWIM_VOICE, sfx_pick(&sfx_fuse), 100, (int)(FULL_VOLUME * gain), SOUND_CATEGORY_AMBIENT, pan);
}

void sound_play_bow_at(f32 pitch, f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_BOW_VOICE, sfx_pick(&sfx_bow), pitch_percent(pitch), (int)(BOW_VOLUME * gain), SOUND_CATEGORY_HOSTILE, pan);
}

/* Keeps one clip going, started over when it ends, at a volume that follows what makes it. */
static void sound_keep(const SfxClip *clip, int loud, f32 pan)
{
	int v, playing = -1;
	if (!sound_ready || !clip) return;
	for (v = SOUND_POOL_FIRST; v < MAX_SND_VOICES; ++v)
		if (voice_info[v].clip == clip->data && !voice_idle(v)) playing = v;
	if (loud < 2) {
		if (playing >= 0) voice_stop(playing);
		return;
	}
	if (loud > 200) loud = 200;
	if (playing < 0) sfx_play_pan(SOUND_STEP_VOICE, clip, 100, loud, SOUND_CATEGORY_AMBIENT, pan);
	else if (abs(voice_base_volume[playing] - loud) > 4) {
		voice_base_volume[playing] = (u8)loud;
		update_voice_volume(playing);
	}
}

void sound_minecart(f32 volume, f32 x, f32 y, f32 z)
{
	f32 gain, pan = 0.0f;
	if (volume > 0.0f && !mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) volume = 0.0f;
	sound_keep(sfx_pick(&sfx_minecart), (int)(volume * 200.0f), pan);
}

/* MovingSoundMinecartRiding */
void sound_minecart_inside(f32 volume)
{
	sound_keep(sfx_pick(&sfx_minecart_inside), (int)(volume * 100.0f), 0.0f);
}

/* Entity.handleWaterMovement and moveEntity: game.neutral.swim.splash at a fifth of the speed, game.neutral.swim at 0.35 of it. */
void sound_play_wet_at(int splash, f32 speed, f32 x, f32 y, f32 z)
{
	f32 gain, pan, volume = speed * (splash ? 0.2f : 0.35f);
	if (volume > 1.0f) volume = 1.0f;
	if (volume < 0.01f || !mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(splash ? SOUND_SPLASH_VOICE : SOUND_STEP_VOICE, sfx_pick(splash ? &sfx_splash : &sfx_swim), pitch_percent(1.0f + (sound_unit() - sound_unit()) * 0.4f), (int)(FULL_VOLUME * volume * gain), SOUND_CATEGORY_NEUTRAL, pan);
}

/* Entity.moveEntity: random.fizz at volume 0.7, pitch 1.6 + (r - r) * 0.4. */
void sound_play_doused_at(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 0.7f, &gain, &pan)) return;
	sfx_play_pan(SOUND_LAVA_VOICE, sfx_pick(&sfx_fizz), pitch_percent(1.6f + (sound_unit() - sound_unit()) * 0.4f), (int)(FULL_VOLUME * gain), SOUND_CATEGORY_NEUTRAL, pan);
}

/* An item or orb falling into lava: random.fizz, volume 0.4, pitch 2.0 + 0.4 r. */
void sound_play_burnt_at(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 0.4f, &gain, &pan)) return;
	sfx_play_pan(SOUND_LAVA_VOICE, sfx_pick(&sfx_fizz), pitch_percent(2.0f + sound_unit() * 0.4f), (int)(FULL_VOLUME * gain), SOUND_CATEGORY_AMBIENT, pan);
}

void sound_play_fizz_at(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 0.5f, &gain, &pan)) return;
	sfx_play_pan(SOUND_LAVA_VOICE, sfx_pick(&sfx_fizz), pitch_percent(2.6f + (sound_unit() - sound_unit()) * 0.8f), (int)(FULL_VOLUME * gain), SOUND_CATEGORY_AMBIENT, pan);
}

/* World.playAuxSFX 1004, a fire punched out: random.fizz at volume 0.5, pitch 2.6 + (r - r) * 0.8. */
void sound_play_extinguish(void)
{
	sfx_play(SOUND_BREAK_VOICE, sfx_pick(&sfx_fizz), pitch_percent(2.6f + (sound_unit() - sound_unit()) * 0.8f), FULL_VOLUME / 2, SOUND_CATEGORY_BLOCKS);
}

/* EntityPlayer.updateItemUse: random.eat at volume 0.5 + 0.5 * (0 or 1), pitch 1 + (r - r) * 0.2. */
void sound_play_eat(void)
{
	sfx_play(SOUND_HIT_VOICE, sfx_pick(&sfx_eat), pitch_percent(1.0f + (sound_unit() - sound_unit()) * 0.2f), FULL_VOLUME / 2 + (int)(sound_unit() * 2.0f) * (FULL_VOLUME / 2), SOUND_CATEGORY_PLAYERS);
}

/* Whether a block sounds like wood: planks, logs, fences, doors and the rest of what Material.wood covers. */
int material_is_wood(int block) { return material_for_block(block) == MAT_WOOD; }

/* A door opened or closed (level event 1003 of 1.7.10): open or close at random, half and half, volume 1, pitch 0.9 to 1, from the middle of the block. */
void sound_play_door(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_HIT_VOICE, sfx_pick(sound_unit() < 0.5f ? &sfx_door_open : &sfx_door_close), pitch_percent(0.9f + sound_unit() * 0.1f), (int)(FULL_VOLUME * gain), SOUND_CATEGORY_BLOCKS, pan);
}

/* BlockPistonBase.onBlockEventReceived: tile.piston.out at volume 0.5 and pitch 0.6 to 0.85, tile.piston.in at 0.6 to 0.75. */
void sound_play_piston(int out, f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 0.5f, &gain, &pan)) return;
	sfx_play_pan(SOUND_HIT_VOICE, sfx_pick(out ? &sfx_piston_out : &sfx_piston_in), pitch_percent(0.6f + sound_unit() * (out ? 0.25f : 0.15f)), (int)(FULL_VOLUME * gain), SOUND_CATEGORY_BLOCKS, pan);
}

/* EntityPlayer.addExperienceLevel: random.levelup at 0.75 of the share of level 30, pitch 1. */
void sound_play_levelup(int level)
{
	f32 share = level > 30 ? 1.0f : (f32)level / 30.0f;
	sfx_play(SOUND_BOWHIT_VOICE, sfx_pick(&sfx_levelup), 100, (int)(share * 0.75f * FULL_VOLUME), SOUND_CATEGORY_PLAYERS);
}

/* TileEntityNote.triggerNote: the instrument's clip at volume 3 (so it carries 48 blocks) and pitch 2 ^ ((note - 12) / 12). Instruments: 0 harp, 1 bass drum, 2 snare, 3 hat, 4 bass attack. */
void sound_play_note(int instrument, int note, f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (instrument < 0 || instrument > 4 || !mob_sound_mix(x, y, z, 3.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_BOW_VOICE, sfx_pick(&sfx_note[instrument]), pitch_percent(powf(2.0f, (f32)(note - 12) / 12.0f)), (int)(FULL_VOLUME * gain), SOUND_CATEGORY_BLOCKS, pan);
}

/* World.func_147467_a: ambient.cave.cave at volume 0.7, pitch 0.8 to 1. */
/* ambient.weather.rain and ambient.weather.thunder */
void sound_play_rain(int volume, int pitch)
{
	sfx_play(SOUND_WATER_VOICE, sfx_pick(&sfx_rain), (u32)pitch, volume, SOUND_CATEGORY_AMBIENT);
}

void sound_play_thunder(void)
{
	sfx_play(SOUND_EXPLOSION_VOICE, sfx_pick(&sfx_thunder), pitch_percent(0.8f + sound_unit() * 0.2f), 255, SOUND_CATEGORY_AMBIENT);
}

void sound_play_cave(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 0.7f, &gain, &pan)) return;
	sfx_play_pan(SOUND_EXPLOSION_VOICE, sfx_pick(&sfx_cave), pitch_percent(0.8f + sound_unit() * 0.2f), (int)(FULL_VOLUME * gain), SOUND_CATEGORY_AMBIENT, pan);
}

/* EntityPlayer.getHurtSound: game.player.hurt, one of the three hits at volume 1 and pitch 1 +- 0.2. */
void sound_play_player_hurt(void)
{
	sfx_play(SOUND_MOB_HURT_VOICE, sfx_pick(&sfx_player_hurt), pitch_percent(1.0f + (sound_unit() - sound_unit()) * 0.2f), FULL_VOLUME, SOUND_CATEGORY_PLAYERS);
}

/* EntityLivingBase.fall: game.neutral.hurt.fall.big for a fall costing more than 4, small otherwise, at volume 1 and pitch 1. A mob kind below 0 is the player; the others are heard from where they land. */
void sound_play_fall(int big, int mob_kind, f32 x, f32 y, f32 z)
{
	f32 gain = 1.0f, pan = 0.0f;
	if (mob_kind >= 0 && !mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_BOWHIT_VOICE, sfx_pick(big ? &sfx_fall_big : &sfx_fall_small), 100, (int)(FULL_VOLUME * gain), mob_kind >= 0 ? mob_category(mob_kind) : SOUND_CATEGORY_PLAYERS, pan);
}

/* EntityLivingBase.fall, for a mob: the step of the ground it was taken on, at half volume and three quarters of the pitch. */
void sound_play_landing_at(int block, f32 x, f32 y, f32 z)
{
	const int type = material_for_block(block);
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 0.5f, &gain, &pan)) return;
	sfx_play_pan(SOUND_STEP_VOICE, sfx_pick(step_set(type)), pitch_percent(0.75f * type_pitch(type)), (int)(FULL_VOLUME * type_volume(type) * gain), SOUND_CATEGORY_NEUTRAL, pan);
}

/* EntityFishHook: random.splash at volume 0.25, when a fish bites. */
void sound_play_bite_at(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 0.25f, &gain, &pan)) return;
	sfx_play_pan(SOUND_SPLASH_VOICE, sfx_pick(&sfx_bite), pitch_percent(1.0f + (sound_unit() - sound_unit()) * 0.4f), (int)(255.0f * 2.0f * gain), SOUND_CATEGORY_NEUTRAL, pan); /* louder than there: it is the only sign a player gets who watches the rod */
}

/* TileEntityChest: random.chestopen or random.chestclosed at volume 0.5, pitch r * 0.1 + 0.9. */
void sound_play_chest(int open)
{
	sfx_play(SOUND_HIT_VOICE, sfx_pick(open ? &sfx_chest_open : &sfx_chest_close), pitch_percent(0.9f + sound_unit() * 0.1f), FULL_VOLUME / 2, SOUND_CATEGORY_BLOCKS);
}

/* Drinking: random.drink, the same cadence as eating. */
void sound_play_swallow(void)
{
	sfx_play(SOUND_HIT_VOICE, sfx_pick(&sfx_drink), pitch_percent(1.0f + (sound_unit() - sound_unit()) * 0.2f), FULL_VOLUME / 2, SOUND_CATEGORY_PLAYERS);
}

/* Finishing a meal: random.burp at volume 0.5, pitch r * 0.1 + 0.9. */
void sound_play_burp(void)
{
	sfx_play(SOUND_HIT_VOICE, sfx_pick(&sfx_burp), pitch_percent(0.9f + sound_unit() * 0.1f), FULL_VOLUME / 2, SOUND_CATEGORY_PLAYERS);
}

/* A tool or armour piece that wore out: random.break at volume 0.8, pitch 0.8 + r * 0.4. */
/* random.anvil_use and random.anvil_break, the anvil's level events */
void sound_play_anvil(int broke)
{
	sfx_play(SOUND_HIT_VOICE, sfx_pick(broke ? &sfx_anvil_break : &sfx_anvil_use), pitch_percent(0.9f + sound_unit() * 0.1f), 160, SOUND_CATEGORY_BLOCKS);
}

/* Level event 1022, a falling anvil come down: random.anvil_land at volume 0.3 */
void sound_play_anvil_land_at(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_BREAK_VOICE, sfx_pick(&sfx_anvil), pitch_percent(0.9f + sound_unit() * 0.1f), (int)(FULL_VOLUME * 0.3f * gain), SOUND_CATEGORY_BLOCKS, pan);
}

void sound_play_item_break(void)
{
	sfx_play(SOUND_BREAK_VOICE, sfx_pick(&sfx_itembreak), pitch_percent(0.8f + sound_unit() * 0.4f), 160, SOUND_CATEGORY_PLAYERS);
}

/* creeper.primed is random.fuse at volume 1, pitch 0.5. */
void sound_play_primed_at(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_SWIM_VOICE, sfx_pick(&sfx_fuse), 50, (int)(FULL_VOLUME * gain), mob_category(MOB_CREEPER), pan);
}

/* RenderGlobal's level event 2002: game.potion.smash, the clips of breaking glass, at volume 1, pitch r * 0.1 + 0.9. */
void sound_play_smash_at(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_BREAK_VOICE, sfx_pick(&sfx_dig[MAT_GLASS]), pitch_percent(0.9f + sound_unit() * 0.1f), (int)(FULL_VOLUME * gain), SOUND_CATEGORY_PLAYERS, pan);
}

/* ItemFlintAndSteel: fire.ignite at volume 1, pitch 0.8 + 0.4 r. */
void sound_play_ignite(void)
{
	sfx_play(SOUND_BREAK_VOICE, sfx_pick(&sfx_ignite), pitch_percent(0.8f + sound_unit() * 0.4f), FULL_VOLUME, SOUND_CATEGORY_BLOCKS);
}

/* BlockFire.randomDisplayTick: fire.fire at volume 1 + r and pitch 0.3 + 0.7 r. */
void sound_play_fire(f32 x, f32 y, f32 z)
{
	f32 volume = 1.0f + sound_unit(), gain, pan;
	if (!mob_sound_mix(x, y, z, volume, &gain, &pan)) return;
	sfx_play_pan(SOUND_WATER_VOICE, sfx_pick(&sfx_fire), pitch_percent(0.3f + sound_unit() * 0.7f), (int)(FULL_VOLUME * gain), SOUND_CATEGORY_AMBIENT, pan);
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

static const int mob_event_voices[SOUND_MOB_EVENT_COUNT] = { SOUND_MOB_AMBIENT_VOICE, SOUND_MOB_HURT_VOICE, SOUND_MOB_DEATH_VOICE, SOUND_STEP_VOICE, SOUND_MOB_ATTACK_VOICE, SOUND_MOB_ATTACK_VOICE, SOUND_MOB_HURT_VOICE, SOUND_MOB_DEATH_VOICE, SOUND_MOB_ATTACK_VOICE, SOUND_STEP_VOICE, SOUND_STEP_VOICE, SOUND_STEP_VOICE };
static const int mob_event_volumes[SOUND_MOB_EVENT_COUNT] = { MOB_AMBIENT_VOLUME, MOB_HURT_VOLUME, MOB_DEATH_VOLUME, MOB_STEP_VOLUME, MOB_ATTACK_VOLUME, MOB_ATTACK_VOLUME, MOB_HURT_VOLUME, MOB_DEATH_VOLUME, MOB_ATTACK_VOLUME, MOB_STEP_VOLUME, MOB_STEP_VOLUME, 120 };

/*
 * A mob kind's clips are opened and decoded by the sound thread, one after another, starting when a mob of the kind spawns.
 * A sound asked for before its clip has loaded waits for it a little while, see sound_play_late. The kinds least recently heard are dropped again when the mob
 * clips hold more than MOB_PCM_BUDGET bytes of MEM2, so a world with every kind of mob in it cannot grow without bound. Those heard a moment ago
 * stay up to MOB_PCM_LIMIT, or a busy place would throw out clips it needs again a second later and be silent while they load.
 */
#define MOB_PCM_BUDGET (5u * 512u * 1024u)
#define MOB_PCM_LIMIT (9u * 512u * 1024u) /* what kinds heard within the last minute may hold: a farm, a horse and a night's monsters are more than the budget */
#define MOB_HEARD_MS 60000u
enum { MOB_SND_NONE, MOB_SND_LOADING, MOB_SND_READY };
static u8 mob_sounds_state[SOUND_KINDS];
static u16 mob_events_done[SOUND_KINDS]; /* bit per event: all its clips are in */
static u8 mob_load_queue[SOUND_KINDS];
static int mob_load_queued;
static u32 mob_kind_bytes[SOUND_KINDS];
static u32 mob_last_used[SOUND_KINDS];
static u32 mob_use_clock;
static u64 mob_heard_at[SOUND_KINDS];
static u32 mob_pcm_bytes;
static u64 mob_retry_at[SOUND_KINDS];
static u64 mob_short; /* bit per kind: a clip of it found no memory */

static void sfx_free_set(SfxSet *set)
{
	int n;
	for (n = 0; n < set->count; ++n) {
		sound_stop_clip(set->clip[n].data); /* a playing clip would read freed memory */
		mem2_free(set->clip[n].data);
		set->clip[n].data = NULL;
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
	const u64 now = ticks_to_millisecs(gettime());
	mob_last_used[kind] = ++mob_use_clock;
	mob_heard_at[kind] = now;
	if (mob_sounds_state[kind] == MOB_SND_READY && mob_retry_at[kind] && now > mob_retry_at[kind]) mob_sounds_unload(kind);
	if (mob_sounds_state[kind] != MOB_SND_NONE) return;
	while (mob_pcm_bytes > MOB_PCM_BUDGET) {
		int oldest = -1;
		for (v = 0; v < SOUND_KINDS; ++v) {
			if (mob_sounds_state[v] == MOB_SND_READY && v != kind && (oldest < 0 || mob_last_used[v] < mob_last_used[oldest])) oldest = v;
		}
		if (oldest < 0 || (mob_pcm_bytes <= MOB_PCM_LIMIT && now - mob_heard_at[oldest] < MOB_HEARD_MS)) break;
		mob_sounds_unload(oldest);
	}
	mob_sounds_state[kind] = MOB_SND_LOADING;
	mob_events_done[kind] = 0;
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
	u8 *data;
	Adpcm pack;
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
	static short slice[MOB_DECODE_SLICE_FRAMES * 2];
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
		got = want ? stb_vorbis_get_samples_short_interleaved(mob_job.vorbis, mob_job.channels, slice, (int)(want * (u32)mob_job.channels)) : 0;
		if (got > 0) {
			adpcm_pack(&mob_job.pack, mob_job.data, mob_job.done, slice, (u32)got, mob_job.channels);
			mob_job.done += (u32)got;
			return 1;
		}
		mob_job.frames = mob_job.done; /* all of it, or the file ended early */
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

/*
 * A sound asked for before its clip was there. It is played once the clip has come, if that is soon enough to still belong to what made it,
 * and until then its clip goes before all others. These used to be lost: the first groan of a kind, the first hit on it, a portal's hum.
 */
#define LATE_SOUNDS 8
#define LATE_MS 900u
#define LATE_PORTAL_MS 2500u /* its clip lasts four seconds and so does the walk through */
static struct { u64 until; u32 pitch; f32 pan; s16 volume; u8 kind, event, hint, category; } late_sounds[LATE_SOUNDS];

static int mob_event_missing(int kind, int event)
{
	return !sfx_mob[kind][event].count && !(mob_events_done[kind] >> event & 1u) && mob_sounds_state[kind] == MOB_SND_LOADING;
}

static void sound_play_late(int kind, int event, int hint, u32 pitch, int volume, SoundCategory category, f32 pan)
{
	const u64 now = ticks_to_millisecs(gettime());
	int i;
	if (!mob_event_missing(kind, event)) return;
	for (i = 0; i < LATE_SOUNDS; ++i)
		if (late_sounds[i].until > now && late_sounds[i].kind == kind && late_sounds[i].event == event) return; /* one of a kind is enough */
	for (i = 0; i < LATE_SOUNDS && late_sounds[i].until > now; ++i) {}
	if (i == LATE_SOUNDS) return;
	late_sounds[i].until = now + (kind == SOUND_KIND_PORTAL ? LATE_PORTAL_MS : LATE_MS);
	late_sounds[i].pitch = pitch;
	late_sounds[i].pan = pan;
	late_sounds[i].volume = (s16)volume;
	late_sounds[i].kind = (u8)kind;
	late_sounds[i].event = (u8)event;
	late_sounds[i].hint = (u8)hint;
	late_sounds[i].category = (u8)category;
}

/* A clip has come: what waited for it is heard. */
static void late_play(int kind, int event)
{
	const u64 now = ticks_to_millisecs(gettime());
	int i;
	for (i = 0; i < LATE_SOUNDS; ++i) {
		if (!late_sounds[i].until || late_sounds[i].kind != kind || late_sounds[i].event != event) continue;
		if (late_sounds[i].until > now)
			sfx_play_pan(late_sounds[i].hint, sfx_pick(&sfx_mob[kind][event]), late_sounds[i].pitch, late_sounds[i].volume, (SoundCategory)late_sounds[i].category, late_sounds[i].pan);
		late_sounds[i].until = 0;
	}
}

/* The next clip to load. What is waited for comes first; then one clip for every event of the kind at the head of the queue, before any gets a second. Returns 0 when that kind has all. */
static int mob_next_clip(int *kind, int *event)
{
	const u64 now = ticks_to_millisecs(gettime());
	int i, e, v;
	for (i = 0; i < LATE_SOUNDS; ++i)
		if (late_sounds[i].until > now && mob_event_missing(late_sounds[i].kind, late_sounds[i].event)) {
			*kind = late_sounds[i].kind;
			*event = late_sounds[i].event;
			return 1;
		}
	*kind = mob_load_queue[0];
	for (v = 0; v < MOB_SFX_VARIANTS; ++v)
		for (e = 0; e < SOUND_MOB_EVENT_COUNT; ++e)
			if (sfx_mob[*kind][e].count == v && !(mob_events_done[*kind] >> e & 1u)) {
				*event = e;
				return 1;
			}
	return 0;
}

/* Moves the loading on, whenever the sound thread has given the job back. */
static void mob_load_one(void)
{
	static int kind, event; /* of the job */
	const int state = mob_job.state;
	SfxSet *set;
	if (mob_load_queued <= 0 || state == CLIP_OPEN || state == CLIP_DECODE || state == CLIP_DROP) return;
	if (state == CLIP_OPENED) {
		mob_job.pack = (Adpcm){ 0, 0 };
		mob_job.data = mem2_alloc(clip_bytes(mob_job.frames));
		if (!mob_job.data) mob_short |= 1ull << kind;
		clip_hand_over(mob_job.data ? CLIP_DECODE : CLIP_DROP);
		return;
	}
	mob_job.state = CLIP_IDLE;
	if (state == CLIP_IDLE) {
		if (mob_next_clip(&kind, &event)) {
			snprintf(mob_job.path, sizeof mob_job.path, SFX_DIRECTORY "/mob/%s/%s%d.ogg", mob_sound_names[kind], mob_sound_events[event], sfx_mob[kind][event].count + 1);
			clip_hand_over(CLIP_OPEN);
			return;
		}
		/* the kind at the head of the queue has everything there is */
		kind = mob_load_queue[0];
		mob_sounds_state[kind] = MOB_SND_READY;
		mob_retry_at[kind] = mob_short >> kind & 1u ? ticks_to_millisecs(gettime()) + 10000u : 0; /* memory ran out: what is missing is tried again later */
		mob_short &= ~(1ull << kind);
		memmove(mob_load_queue, mob_load_queue + 1, (size_t)(--mob_load_queued));
		return;
	}
	set = &sfx_mob[kind][event];
	if (state == CLIP_DECODED && mob_job.frames > 0) {
		SfxClip *clip = &set->clip[set->count];
		const u32 bytes = clip_bytes(mob_job.frames);
		clip->data = mob_job.data;
		clip->frames = mob_job.frames;
		clip->rate = (u32)mob_job.rate;
		mob_job.data = NULL;
		++set->count;
		mob_kind_bytes[kind] += bytes;
		mob_pcm_bytes += bytes;
		if (set->count >= MOB_SFX_VARIANTS) mob_events_done[kind] |= (u16)(1u << event);
		if (set->count == 1) late_play(kind, event);
		return;
	}
	if (state == CLIP_DECODED) {
		mem2_free(mob_job.data);
		mob_job.data = NULL;
	}
	mob_events_done[kind] |= (u16)(1u << event); /* no more variants, or no such sound */
}

/* As far as it goes without the sound thread, so that a frame is not spent on each turn of the hand. */
static void mob_load_step(void)
{
	int state;
	do {
		state = mob_job.state;
		mob_load_one();
	} while (mob_load_queued > 0 && (state == CLIP_DECODED || state == CLIP_FAILED || state == CLIP_IDLE) && mob_job.state == CLIP_IDLE);
}

static const SfxClip *mob_clip(int kind, int event)
{
	if (kind < 0 || kind >= SOUND_KINDS) return NULL;
	sound_mob_prefetch(kind);
	return sfx_pick(&sfx_mob[kind][event]);
}

static void mob_play(int kind, int event, u32 pitch, int volume, SoundCategory category, f32 pan)
{
	const SfxClip *clip = mob_clip(kind, event);
	if (clip) sfx_play_pan(mob_event_voices[event], clip, pitch, volume, category, pan);
	else sound_play_late(kind, event, mob_event_voices[event], pitch, volume, category, pan);
}

void sound_play_mob_pitched(int mob_kind, MobSoundEvent event, f32 x, f32 y, f32 z, f32 volume, int child, f32 pitch_scale)
{
	f32 gain, pan;
	u32 pitch = mob_pitch_percent();
	if (mob_kind < 0 || mob_kind >= SOUND_KINDS || event < 0 || event >= SOUND_MOB_EVENT_COUNT) return;
	if (volume <= 0.0f) volume = mob_default_volume(mob_kind);
	if (!mob_sound_mix(x, y, z, volume, &gain, &pan)) return;
	if (child) pitch += 50; /* EntityLiving.getSoundPitch: a baby's pitch is 1.5 instead of 1 */
	pitch = (u32)((f32)pitch * pitch_scale);
	mob_play(mob_kind, event, pitch, (int)(mob_event_volumes[event] * gain), mob_category(mob_kind), pan);
}

void sound_play_mob_ex(int mob_kind, MobSoundEvent event, f32 x, f32 y, f32 z, f32 volume, int child)
{
	sound_play_mob_pitched(mob_kind, event, x, y, z, volume, child, 1.0f);
}

void sound_play_mob_at(int mob_kind, MobSoundEvent event, f32 x, f32 y, f32 z)
{
	sound_play_mob_ex(mob_kind, event, x, y, z, mob_default_volume(mob_kind), 0);
}

void sound_play_mob(int mob_kind, MobSoundEvent event)
{
	if (mob_kind < 0 || mob_kind >= SOUND_KINDS || event < 0 || event >= SOUND_MOB_EVENT_COUNT) return;
	mob_play(mob_kind, event, 100, mob_event_volumes[event], mob_category(mob_kind), 0.0f);
}

/* EntityFireworkRocket's launch at volume 3, and EntityFireworkStarterFX's blasts at 20, which past sixteen blocks are clips of their own. */
void sound_play_portal(int entering, f32 x, f32 y, f32 z)
{
	const int event = entering ? SOUND_MOB_SPECIAL : SOUND_MOB_AMBIENT;
	const u32 pitch = pitch_percent(0.8f + sound_unit() * 0.4f);
	f32 gain, pan;
	if (entering) mob_play(SOUND_KIND_PORTAL, event, pitch, 100, SOUND_CATEGORY_MASTER, 0.0f); /* PositionedSoundRecord for the interface: from nowhere in particular */
	else if (mob_sound_mix(x, y, z, 0.5f, &gain, &pan)) mob_play(SOUND_KIND_PORTAL, event, pitch, (int)(FULL_VOLUME * gain), SOUND_CATEGORY_BLOCKS, pan);
}

void sound_play_firework(FireworkSound cue, f32 x, f32 y, f32 z)
{
	static const u8 near_clip[] = { SOUND_MOB_AMBIENT, SOUND_MOB_HURT, SOUND_MOB_DEATH, SOUND_MOB_ATTACK };
	static const u8 far_clip[] = { SOUND_MOB_AMBIENT, SOUND_MOB_HURT_BIG, SOUND_MOB_DEATH_BIG, SOUND_MOB_SPECIAL_BIG };
	const f32 dx = x - player_x, dy = y - player_y, dz = z - player_z;
	const int event = dx * dx + dy * dy + dz * dz >= 256.0f ? far_clip[cue] : near_clip[cue];
	const f32 pitch = cue == FIREWORK_LAUNCH ? 1.0f : cue == FIREWORK_TWINKLE ? 0.9f + sound_unit() * 0.15f : 0.95f + sound_unit() * 0.1f;
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, cue == FIREWORK_LAUNCH ? 3.0f : 20.0f, &gain, &pan)) return;
	mob_play(SOUND_KIND_FIREWORK, event, pitch_percent(pitch), (int)(FULL_VOLUME * gain), SOUND_CATEGORY_AMBIENT, pan);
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

void sound_play_bowhit_at(f32 x, f32 y, f32 z)
{
	f32 gain, pan;
	if (!mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	sfx_play_pan(SOUND_BOWHIT_VOICE, sfx_pick(&sfx_bowhit), (u32)(100.0f * 1.2f / (0.9f + 0.2f * (f32)(sound_random() % 100u) / 100.0f)), (int)(BOW_VOLUME * gain), SOUND_CATEGORY_PLAYERS, pan);
}

void sound_play_mob_step_at(int mob_kind, int block, f32 x, f32 y, f32 z)
{
	const SfxClip *clip;
	f32 gain, pan;
	f32 loud = mob_kind == MOB_IRON_GOLEM ? (f32)FULL_VOLUME / (f32)MOB_STEP_VOLUME : 1.0f; /* the golem's walk plays at volume 1, other steps at 0.15 */
	if (mob_kind < 0 || mob_kind >= SOUND_KINDS || !mob_sound_mix(x, y, z, 1.0f, &gain, &pan)) return;
	/* EntityHorse.playStepSound: hooves ring on wood */
	clip = mob_clip(mob_kind, (mob_kind == MOB_HORSE || (mob_kind >= SOUND_KIND_DONKEY && mob_kind <= SOUND_KIND_ZOMBIE_HORSE)) && material_for_block(block) == MAT_WOOD ? SOUND_MOB_WOOD : SOUND_MOB_STEP);
	if (!clip) {
		/* the block's own step, from where the mob is */
		int type = material_for_block(block);
		sfx_play_pan(SOUND_STEP_VOICE, sfx_pick(step_set(type)), (u32)(100.0f * type_pitch(type)), (int)(STEP_VOLUME * type_volume(type) * gain), mob_category(mob_kind), pan);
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
	if (before == MUSIC_SURVIVAL || before == MUSIC_NETHER || before == MUSIC_END || before == MUSIC_BOSS) music_play_game(1);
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
	if (in_nether()) {
		/* a disc still playing belongs to the dimension it was left in */
		music_request(MUSIC_NETHER, nether_music_files, NETHER_MUSIC_COUNT);
		return;
	}
	if (in_end()) {
		if (mobs_dragon_lives()) music_request(MUSIC_BOSS, boss_music_files, 1);
		else music_request(MUSIC_END, end_music_files, 1);
		return;
	}
	if (survival) music_request(MUSIC_SURVIVAL, survival_music_files, SURVIVAL_MUSIC_COUNT);
	else music_request(MUSIC_CREATIVE, creative_music_files, CREATIVE_MUSIC_COUNT);
}

void music_stop(void)
{
	music_wanted = MUSIC_NONE;
	music_halt();
}
