#include <time.h>
#include <limits.h>
#include "progress.h"
#include "trade.h"
#include "village.h"
#include "devices.h"
#include "achievements.h"
#include "weather.h"
#include "names.h"
#include "blockdata.h"
#include "mobs.h"
#include "end.h"
#include "structures.h"
#include "enchant.h"
#include "arrows.h"
#include "boats.h"
#include "container.h"
#include "projectiles.h"
#include "particles.h"
#include "blocks.h"
#include "chunks.h"
#include "gameplay.h"
#include "items.h"
#include "effects.h"
#include "lighting.h"
#include "sound.h"
#include "state.h"
#include "world.h"
#include "world_edit.h"
#include "worldgen.h"
#include "javarand.h"
#include "player_view.h"
#include "brewing.h"
#include "blast.h"
#include "carts.h"
#include <ogc/lwp_watchdog.h>
#include "menu.h"

#define MOB_NO_GOAL 0x7fffffff /* goal sentinel that forces a new path search */
#define MOB_PI 3.1415927f
#define MOB_TWO_PI 6.2831853f
/* Natural spawning. 1.7.10 lets 70 monsters, 10 animals, 15 bats and 5 squid live per 256 chunks and spreads them over a circle of 128 blocks round the player.
 * Here a mob only lives inside MOB_ACTIVE_RANGE, so each cap is the share of that crowd which belongs in the smaller circle: the same density, without the mobs nobody meets. */
#define MOB_SPAWN_BEAT 4.0f /* ticks between spawn tries; one known floor each time is about what the blind tries of 1.7.10 come to */
#define MOB_SPAWN_NEAR 24.0f /* blocks from the player */
#define MOB_SPAWN_AHEAD 46.0f /* how far out a player on the move finds new mobs, out of sight; one standing still gets them only where they act */
#define MOB_SPAWN_REACH 24 /* blocks above and below the player that are looked at */
#define MOB_SPAWN_LAYER 12 /* past this far up or down, open air and caves do not spawn for one another */
#define MOB_SPAWN_SPARE 6 /* mob places natural spawning leaves for eggs, spawners, births and villages */
#define MOB_HOSTILE_NEAR 8 /* monsters inside MOB_ACTIVE_RANGE */
#define MOB_HOSTILE_CAP 14 /* and in all, with those left behind up to MOB_DESPAWN_RANGE */
#define MOB_BAT_CAP 2
#define MOB_SQUID_CAP 1 /* fewer than this let a new group in, which may be of four */
#define MOB_OCELOT_CAP 4
#define MOB_CREATURE_CAP 4 /* animals within STASH_COUNT_RANGE below which new ones come */
#define MOB_HERD_CHANCE 0.1f /* BiomeGenBase.getSpawningChance */
#define VANILLA_Y(y) ((y) - VANILLA_Y_OFFSET) /* a height of 1.7.10 in this world */
#define MOB_ACTIVE_RANGE 40.0f /* blocks; beyond this mobs are frozen */
#define MOB_DESPAWN_RANGE 64.0f /* blocks; beyond this mobs are removed */
#define MOB_FAR_RANGE 24.0f /* blocks; beyond this mobs think less often */
#define MOB_SIGHT_RANGE 16.0f
#define MOB_ZOMBIE_SIGHT_RANGE 40.0f /* zombie followRange attribute */
#define MOB_BURN_TICKS 160.0f /* setFire(8) */
#define SKELETON_EYE_HEIGHT 1.74f /* EntitySkeleton.getEyeHeight */
#define MOB_WANDER_RANGE 10.0f /* blocks, Minecraft wander range */
#define MOB_FLEE_RANGE 8.0f
#define MOB_FLEE_TICKS 60.0f
#define MOB_FUSE_START 3.0f /* blocks; EntityAICreeperSwell starts inside this range */
#define MOB_FUSE_ABORT 7.0f /* blocks; and gives up beyond this one */
#define MOB_CREEPER_POWER 3.0f /* EntityCreeper explosionRadius */
#define MOB_HURT_TICKS 10.0f /* red flash after a hit */
#define MOB_GROW_TICKS 24000.0f /* a baby grows up after 20 minutes */
#define MOB_BREED_COOLDOWN 6000.0f /* parents wait 5 minutes */
#define MOB_LOVE_TICKS 600.0f /* 30 seconds in love */
#define MOB_MATE_RANGE 8.0f
#define MOB_TEMPT_RANGE 10.0f
#define MOB_BABY_FOREVER -1.0e9f /* baby zombies stay babies */
#define MOB_FALL_SAFE 3.0f /* blocks a mob falls unharmed */
#define MOB_ENDER_ANGER 1200.0f /* ticks an enderman stays angry after a stare or a hit */
#define MOB_SPIDER_LIGHT 12 /* the light level at which brightness passes 0.5: from here spiders leave the player alone */
#define MOB_DESPAWN_NEAR 32.0f /* blocks inside which a mob never despawns at random */
#define MOB_DESPAWN_AGE 600.0f /* ticks a mob spends out there before it may despawn at random */
#define MOB_ATTACK_TICKS 20.0f
#define MOB_PLAYER_HIT 1.0f /* damage per fist hit */
#define MOB_CRIT_SCALE 1.5f /* falling hits */
#define MOB_REACH 4.5f /* blocks, matches the player's block reach */
#define MOB_THINK_NEAR 4.0f /* ticks between decisions near the player */
#define MOB_THINK_FAR 16.0f /* ticks between decisions far away */
#define MOB_TURN_RATE 0.5236f /* radians per tick, 30 degrees as EntityMoveHelper */
#define MOB_WALK_ALIGNMENT 0.08f /* radians; finish turning before beginning a walk */
#define MOB_SOUND_RANGE 20.0f /* ambient sounds outside this distance are skipped */
#define MOB_PACE_RATE 0.25f /* share of the speed ramp covered per tick */
#define MOB_LIFT_DECAY 0.4f /* share of the step offset removed per tick */
#define MOB_LIMB_SCALE 4.0f /* limb swing amount per block per tick, Minecraft */
#define MOB_LIMB_EASE 0.4f /* share of the limb swing amount covered per tick */
#define MOB_CLIMB_SPEED 0.12f /* blocks per tick */
#define MOB_FALL_SPEED 0.9f /* terminal blocks per tick */
#define MOB_HEAD_LIMIT 1.309f /* radians, 75 degrees as in Minecraft. Past it the body turns */
#define MOB_HEAD_YAW_RATE 0.1745f /* radians per tick, 10 degrees, Minecraft look helper */
#define MOB_HEAD_PITCH_RATE 0.6981f /* radians per tick, 40 degrees, Minecraft look helper */
#define MOB_HEAD_PITCH_LIMIT 0.6981f /* radians, 40 degrees */
#define MOB_BODY_MOVE_SPEED 0.002f /* blocks per tick; the body follows the heading above this */
#define MOB_HEAD_STILL 0.2618f /* radians, 15 degrees: a head moving less than this counts as still */
#define MOB_LOOK_CHANCE 0.02f /* chance per tick of an idle look, Minecraft */
#define MOB_LOOK_TICKS 20.0f /* an idle look lasts 20 to 40 ticks */
#define MOB_WATCH_CHANCE 0.02f /* chance per tick to watch a close player, Minecraft */
#define MOB_WATCH_TICKS 40.0f /* a watch lasts 40 to 80 ticks */
#define MOB_WATCH_PASSIVE 6.0f /* blocks */
#define MOB_WATCH_HOSTILE 8.0f /* blocks */
#define MOB_IDLE_MEAN 120.0f /* ticks, Minecraft wander chance 1/120 per tick */
#define MOB_GRAVITY 0.08f /* blocks per tick, per tick, Minecraft living entity gravity */
#define MOB_DRAG 0.02f /* share of vertical speed lost per tick, Minecraft 0.98 */
#define MOB_JUMP_VEL 0.42f /* blocks per tick, Minecraft jump velocity */
#define MOB_SEARCHES_PER_FRAME 1 /* path searches allowed across all mobs each frame */
#define MOB_PATH_STEP 10 /* path cost of one move */
#define MOB_PATH_RANGE 10 /* search window half width in x and z */
#define MOB_PATH_DY 3 /* search window half height */
#define MOB_PATH_EXPAND 64 /* node expansions per search */
#define MOB_PATH_HEAP 1024 /* at most 12 pushes per expansion */
#define MOB_PATH_WIDTH (2 * MOB_PATH_RANGE + 1)
#define MOB_PATH_HEIGHT (2 * MOB_PATH_DY + 1)
#define MOB_PATH_NODES (MOB_PATH_WIDTH * MOB_PATH_WIDTH * MOB_PATH_HEIGHT)

typedef struct {
	f32 health;
	f32 speed; /* blocks per tick */
	f32 attack; /* damage per melee hit */
	f32 reach; /* melee distance in blocks */
	f32 half_width; /* hit box half width in blocks */
	f32 height; /* hit box height in blocks */
	u8 hostile;
} MobDef;

/*
 * Walk speeds follow Minecraft 1.7.10 movementSpeed attributes. The AI sets forward input to
 * speed * attribute, and moveFlying multiplies by the same value again, so steady walking is
 * attribute squared times MOB_SPEED_SCALE blocks per tick. The scale is calibrated on the player
 * (attribute 0.1 walks about 0.216 blocks per tick).
 *
 * The mobs without tasks (isAIEnabled false: spiders, endermen, silverfish, pigmen, blazes) are not that fast: for them getAIMoveSpeed
 * is 0.1 whatever the attribute, which only sets the forward input, and moveFlying counts no more than 1 of that.
 */
#define MOB_SPEED_SCALE 2.16f
#define MOB_OLD_WALK(attribute) ((attribute) * 0.1f * MOB_SPEED_SCALE)
#define MOB_WALK_PIG (0.25f * 0.25f * MOB_SPEED_SCALE)
#define MOB_WALK_COW (0.20f * 0.20f * MOB_SPEED_SCALE)
#define MOB_WALK_SHEEP (0.23f * 0.23f * MOB_SPEED_SCALE)
#define MOB_WALK_CHICKEN (0.25f * 0.25f * MOB_SPEED_SCALE)
#define MOB_WALK_ZOMBIE (0.23f * 0.23f * MOB_SPEED_SCALE)
#define MOB_WALK_SKELETON (0.25f * 0.25f * MOB_SPEED_SCALE)
#define MOB_WALK_CREEPER (0.25f * 0.25f * MOB_SPEED_SCALE)
#define MOB_WALK_SPIDER MOB_OLD_WALK(0.8f)
#define MOB_WALK_WOLF (0.3f * 0.3f * MOB_SPEED_SCALE)
#define MOB_WALK_OCELOT (0.3f * 0.3f * MOB_SPEED_SCALE)
#define MOB_WALK_ENDERMAN MOB_OLD_WALK(0.3f)
#define MOB_ENDERMAN_ANGRY (1.0f / 0.3f) /* 6.2 more, held to 1 */
#define MOB_WALK_SILVERFISH MOB_OLD_WALK(0.6f)
#define MOB_WALK_PIGZOMBIE MOB_OLD_WALK(0.5f)
#define MOB_PIGZOMBIE_ANGRY (0.95f / 0.5f)
#define MOB_WALK_BLAZE MOB_OLD_WALK(0.7f) /* it sets none of its own */
#define MOB_WALK_SNOW_GOLEM (0.2f * 0.2f * MOB_SPEED_SCALE)
#define MOB_WALK_VILLAGER (0.3f * 0.3f * MOB_SPEED_SCALE)
#define MOB_WALK_WITCH (0.25f * 0.25f * MOB_SPEED_SCALE)
#define MOB_WALK_HORSE (0.7f * 0.17f * 0.7f * 0.17f * MOB_SPEED_SCALE) /* AIWander 0.7 times the mean speed attribute 0.17 */
#define MOB_WALK_IRON_GOLEM (0.15f * 0.15f * MOB_SPEED_SCALE) /* AIWander speed 0.6; a hunting golem walks at AI speed 1.0, 2.78 times this */
#define MOB_GOLEM_CHASE_BOOST 2.7778f
#define MOB_VILLAGER_AVOID_RANGE 8.0f
#define MOB_GOLEM_ATTACK_TICKS 10.0f
#define MOB_ANGER_BASE 400.0f /* ticks, 400 plus up to 400 more */
#define MOB_ANGER_ALERT 32.0f /* blocks; a hit pigman angers the pigmen this close */

static const MobDef mob_defs[MOB_COUNT] = {
	{ 10.0f, MOB_WALK_PIG, 0.0f, 0.0f, 0.45f, 0.9f, 0 }, /* pig, attribute 0.25 */
	{ 10.0f, MOB_WALK_COW, 0.0f, 0.0f, 0.45f, 1.3f, 0 }, /* cow, attribute 0.2 */
	{ 8.0f, MOB_WALK_SHEEP, 0.0f, 0.0f, 0.45f, 1.3f, 0 }, /* sheep, attribute 0.23 */
	{ 4.0f, MOB_WALK_CHICKEN, 0.0f, 0.0f, 0.15f, 0.7f, 0 }, /* chicken, attribute 0.25 */
	{ 20.0f, MOB_WALK_ZOMBIE, 3.0f, 2.0f, 0.3f, 1.8f, 1 }, /* zombie, attribute 0.23 */
	{ 20.0f, MOB_WALK_SKELETON, 0.0f, 0.0f, 0.3f, 1.8f, 1 }, /* skeleton, attribute 0.25, melee until arrows exist */
	{ 20.0f, MOB_WALK_CREEPER, 0.0f, 0.0f, 0.3f, 1.8f, 1 }, /* creeper, attribute 0.25 */
	{ 16.0f, MOB_WALK_SPIDER, 2.0f, 1.6f, 0.7f, 0.9f, 1 }, /* spider, attribute 0.8 */
	{ 8.0f, MOB_WALK_WOLF, 2.0f, 2.0f, 0.3f, 0.8f, 0 }, /* wolf, attribute 0.3; an angry one bites for 2 */
	{ 10.0f, MOB_WALK_OCELOT, 0.0f, 0.0f, 0.3f, 0.8f, 0 }, /* ocelot, attribute 0.3 */
	{ 40.0f, MOB_WALK_ENDERMAN, 7.0f, 1.6f, 0.3f, 2.9f, 0 }, /* enderman, attribute 0.3; angry only when stared at or hurt */
	{ 12.0f, MOB_WALK_SPIDER, 2.0f, 1.6f, 0.35f, 0.5f, 1 }, /* cave spider; mineshaft-spawner only */
	{ 8.0f, MOB_WALK_SILVERFISH, 1.0f, 1.2f, 0.15f, 0.7f, 1 }, /* silverfish, attribute 0.6; stronghold/infested-stone only */
	{ 20.0f, MOB_WALK_PIGZOMBIE, 5.0f, 2.0f, 0.3f, 1.8f, 0 }, /* zombie pigman, attack 5, neutral until hit */
	{ 10.0f, 0.0f, 0.0f, 0.0f, 0.475f, 0.95f, 0 }, /* squid, swims by its own rules */
	{ 10.0f, MOB_WALK_COW, 0.0f, 0.0f, 0.45f, 1.3f, 0 }, /* mooshroom, a cow */
	{ 6.0f, 0.0f, 0.0f, 0.0f, 0.25f, MOB_BAT_HEIGHT, 0 }, /* bat, flies by its own rules */
	{ 1.0f, 0.0f, 0.0f, 0.0f, 0.3f, 0.6f, 1 }, /* slime: health is size squared, the box is 0.6 times the size */
	{ 1.0f, 0.0f, 0.0f, 0.0f, 0.3f, 0.6f, 1 }, /* magma cube, same rules */
	{ 10.0f, 0.0f, 0.0f, 0.0f, 2.0f, 4.0f, 1 }, /* ghast, flies by its own rules */
	{ 20.0f, MOB_WALK_BLAZE, 6.0f, 2.0f, 0.3f, 1.8f, 1 }, /* blaze, attribute 0.7 */
	{ 4.0f, MOB_WALK_SNOW_GOLEM, 0.0f, 0.0f, 0.2f, 1.8f, 0 }, /* snow golem, attribute 0.2 */
	{ 20.0f, MOB_WALK_VILLAGER, 0.0f, 0.0f, 0.3f, 1.8f, 0 }, /* villager, attribute 0.5 at AI speed 0.6 */
	{ 100.0f, MOB_WALK_IRON_GOLEM, 7.0f, 2.8f, 0.7f, 2.9f, 0 }, /* iron golem, attribute 0.25; hits mobs for 7 to 21 */
	{ 22.0f, MOB_WALK_HORSE, 0.0f, 0.0f, 0.7f, 1.6f, 0 }, /* horse: 15 to 30 health, a 1.4 by 1.6 box */
	{ 26.0f, MOB_WALK_WITCH, 0.0f, 0.0f, 0.3f, 1.8f, 1 }, /* witch, attribute 0.25; throws potions */
	{ 100.0f, 0.0f, 0.0f, 0.0f, 1.8f, 10.8f, 0 }, /* giant: six times a zombie, with no AI at all in 1.7.10 */
	{ 300.0f, 0.0f, 0.0f, 0.0f, 0.45f, 4.0f, 0 }, /* wither, see boss.inc */
	{ 200.0f, 0.0f, 0.0f, 0.0f, 8.0f, 8.0f, 0 }, /* ender dragon, see boss.inc; blows meet its parts, not this box */
	{ 5.0f, 0.0f, 0.0f, 0.0f, 1.0f, 2.0f, 0 }, /* ender crystal */
};

/* Slimes and magma cubes grow their hit box with size. */
void mobs_fleece_rgb(int colour, u8 out[3])
{
	/* EntitySheep.fleeceColorTable */
	static const u8 table[16][3] = {
		{ 255, 255, 255 }, { 217, 128, 51 }, { 179, 77, 217 }, { 102, 153, 217 }, { 230, 230, 51 }, { 128, 204, 26 }, { 242, 128, 166 }, { 77, 77, 77 },
		{ 153, 153, 153 }, { 77, 128, 153 }, { 128, 64, 179 }, { 51, 77, 179 }, { 102, 77, 51 }, { 102, 128, 51 }, { 153, 51, 51 }, { 26, 26, 26 }
	};
	int k;
	for (k = 0; k < 3; ++k) out[k] = table[colour & 15][k];
}

int mobs_is_baby(const Mob *m)
{
	return m->grow_age < 0.0f;
}

/* EntityAgeable.setScale: a baby's box is half the size, a slime's follows its size. */
static f32 mob_dim_scale(const Mob *m)
{
	if (m->kind == MOB_SLIME || m->kind == MOB_MAGMA_CUBE) return (f32)m->size;
	if (m->kind == MOB_SKELETON && m->variant == 1) return 1.2f;
	return mobs_is_baby(m) ? 0.5f : 1.0f;
}

/* The voice of a mob: donkeys, mules and the undead horses have their own. */
static int mob_voice(const Mob *m)
{
	if (m->kind != MOB_HORSE || m->horse_type == HORSE_HORSE) return m->kind;
	if (m->horse_type <= HORSE_MULE) return SOUND_KIND_DONKEY;
	return m->horse_type == HORSE_ZOMBIE ? SOUND_KIND_ZOMBIE_HORSE : SOUND_KIND_SKELETON_HORSE;
}

/* A mob's sound: a larger slime has the big clips and a louder voice, a baby is pitched higher. */
static void mob_say_at(const Mob *m, int event, f32 pitch)
{
	int ev = event;
	f32 volume = 0.0f;
	if (m->kind == MOB_SLIME || m->kind == MOB_MAGMA_CUBE) {
		volume = 0.4f * (f32)m->size;
		if (m->size > 1) ev = event == SOUND_MOB_HURT ? SOUND_MOB_HURT_BIG : (event == SOUND_MOB_DEATH ? SOUND_MOB_DEATH_BIG : (event == SOUND_MOB_SPECIAL ? SOUND_MOB_SPECIAL_BIG : event));
	}
	if ((m->kind == MOB_BLAZE || m->kind == MOB_WITHER || m->kind == MOB_ZOMBIE) && event == SOUND_MOB_ATTACK) volume = 2.0f; /* level events 1009, 1014 and 1010 */
	if (m->kind == MOB_PIGZOMBIE && event == SOUND_MOB_ATTACK) volume = 2.0f;
	sound_play_mob_pitched(mob_voice(m), (MobSoundEvent)ev, m->x, m->y, m->z, volume, mobs_is_baby(m), pitch);
}

static void mob_say(const Mob *m, int event)
{
	mob_say_at(m, event, 1.0f);
}

static f32 mob_half_width(const Mob *m)
{
	return mob_defs[m->kind].half_width * mob_dim_scale(m);
}

static f32 mob_box_height(const Mob *m)
{
	return mob_defs[m->kind].height * mob_dim_scale(m);
}

f32 mobs_height(int index)
{
	return index >= 0 && index < MOB_MAX ? mob_box_height(&mobs[index]) : 0.0f;
}

Mob mobs[MOB_MAX];
static u32 mob_seed = 1;
static f32 spawn_timer;
static int spawn_beat;
static int sky_dim; /* sky_subtracted() of this frame */
static int searches_left;

/* A* state over the search window. A node is current when its generation matches path_gen. */
static u16 path_seen[MOB_PATH_NODES];
static u16 path_done[MOB_PATH_NODES];
static u16 path_shut[MOB_PATH_NODES]; /* cells a mob cannot stand in */
static u16 path_gen;
static int path_cost[MOB_PATH_NODES];
static int path_parent[MOB_PATH_NODES];
static int path_ox, path_oy, path_oz;

typedef struct {
	int f;
	int node;
} PathEntry;

static PathEntry path_heap[MOB_PATH_HEAP];
static int heap_size;

static int mob_rand_int(int n);
static f32 mob_talk_interval(int kind);
static u32 mob_next(void)
{
	mob_seed ^= mob_seed << 13;
	mob_seed ^= mob_seed >> 17;
	mob_seed ^= mob_seed << 5;
	return mob_seed;
}

/* Random number in [0, 1). */
static f32 mob_rand(void)
{
	return (f32)(mob_next() >> 8) * (1.0f / 16777216.0f);
}

/* Box-Muller, like Random.nextGaussian. */
static f32 mob_gauss(void)
{
	f32 u = mob_rand(), v = mob_rand();
	if (u < 1.0e-6f) u = 1.0e-6f;
	return sqrtf(-2.0f * logf(u)) * cosf(MOB_TWO_PI * v);
}

static void crit_bursts_update(f32 ticks);

static f32 wrap_angle(f32 a)
{
	while (a > MOB_PI) a -= MOB_TWO_PI;
	while (a < -MOB_PI) a += MOB_TWO_PI;
	return a;
}

static f32 clamp_f(f32 v, f32 lo, f32 hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static f32 mob_idle_ticks(void)
{
	return -logf(1.0f - mob_rand()) * MOB_IDLE_MEAN;
}

/* Solid or fluid cell, which a mob body cannot enter. Below the world counts as solid. */
static int path_through_doors; /* a villager's path may lead through a shut wooden door */

static int mob_blocked(int x, int y, int z)
{
	int block;
	if (y < 0) return 1;
	if (y >= CHUNK_HEIGHT) return 0;
	block = block_at(x, y, z);
	if (block == BLOCK_OAK_DOOR && path_through_doors) return 0;
	return is_collidable(block) || is_fluid(block);
}

/* A cell a mob can stand in: free body and head space over solid ground. */
static int mob_cell_free(int x, int y, int z)
{
	if (y < 1 || y + 2 >= CHUNK_HEIGHT) return 0;
	return !mob_blocked(x, y, z) && !mob_blocked(x, y + 1, z) && is_collidable(block_at(x, y - 1, z));
}

/* Finds a standable cell in column x, z within two blocks of y0. */
static int mob_ground(int x, int y0, int z, int *gy)
{
	static const int offsets[5] = { 0, 1, -1, 2, -2 };
	int k;
	for (k = 0; k < 5; ++k) {
		if (mob_cell_free(x, y0 + offsets[k], z)) {
			*gy = y0 + offsets[k];
			return 1;
		}
	}
	return 0;
}

static int node_index(int x, int y, int z)
{
	return ((x - path_ox) * MOB_PATH_WIDTH + (z - path_oz)) * MOB_PATH_HEIGHT + (y - path_oy);
}

static void node_cell(int node, int *x, int *y, int *z)
{
	*y = node % MOB_PATH_HEIGHT + path_oy;
	node /= MOB_PATH_HEIGHT;
	*z = node % MOB_PATH_WIDTH + path_oz;
	*x = node / MOB_PATH_WIDTH + path_ox;
}

static int path_heuristic(int x, int y, int z, int gx, int gy, int gz)
{
	return MOB_PATH_STEP * (abs(x - gx) + abs(z - gz) + abs(y - gy));
}

static void heap_push(int f, int node)
{
	int i = heap_size++;
	while (i > 0) {
		int parent = (i - 1) / 2;
		if (path_heap[parent].f <= f) break;
		path_heap[i] = path_heap[parent];
		i = parent;
	}
	path_heap[i].f = f;
	path_heap[i].node = node;
}

static int heap_pop(void)
{
	int top = path_heap[0].node;
	PathEntry last = path_heap[--heap_size];
	int i = 0;
	while (1) {
		int c = 2 * i + 1;
		if (c >= heap_size) break;
		if (c + 1 < heap_size && path_heap[c + 1].f < path_heap[c].f) ++c;
		if (path_heap[c].f >= last.f) break;
		path_heap[i] = path_heap[c];
		i = c;
	}
	if (heap_size > 0) path_heap[i] = last;
	return top;
}

/* Bounded A* inside the search window. Writes the path into m and returns 1 when the goal is reached. */
static int find_path(Mob *m, int sx, int sy, int sz, int gx, int gy, int gz)
{
	static const int dirs_x[4] = { 1, -1, 0, 0 };
	static const int dirs_z[4] = { 0, 0, 1, -1 };
	static const int dirs_y[3] = { 0, 1, -1 };
	int start, goal, expanded = 0, found = 0, node, x, y, z, i, k, n, count, cost;
	if (abs(gx - sx) > MOB_PATH_RANGE || abs(gz - sz) > MOB_PATH_RANGE || abs(gy - sy) > MOB_PATH_DY) return 0;
	path_ox = sx - MOB_PATH_RANGE;
	path_oy = sy - MOB_PATH_DY;
	path_oz = sz - MOB_PATH_RANGE;
	if (++path_gen == 0) {
		memset(path_seen, 0, sizeof(path_seen));
		memset(path_done, 0, sizeof(path_done));
		memset(path_shut, 0, sizeof(path_shut));
		path_gen = 1;
	}
	start = node_index(sx, sy, sz);
	goal = node_index(gx, gy, gz);
	heap_size = 0;
	path_seen[start] = path_gen;
	path_cost[start] = 0;
	path_parent[start] = -1;
	heap_push(path_heuristic(sx, sy, sz, gx, gy, gz), start);
	while (heap_size > 0 && expanded < MOB_PATH_EXPAND) {
		node = heap_pop();
		if (path_done[node] == path_gen) continue;
		if (node == goal) {
			found = 1;
			break;
		}
		path_done[node] = path_gen;
		++expanded;
		node_cell(node, &x, &y, &z);
		for (i = 0; i < 4; ++i) {
			int nx = x + dirs_x[i], nz = z + dirs_z[i];
			if (abs(nx - sx) > MOB_PATH_RANGE || abs(nz - sz) > MOB_PATH_RANGE) continue;
			for (k = 0; k < 3; ++k) {
				int ny = y + dirs_y[k];
				if (abs(ny - sy) > MOB_PATH_DY) continue;
				n = node_index(nx, ny, nz);
				/* the cheap tests first: a cell already settled, already reached as cheaply, or known to be shut needs no look at the world */
				if (path_done[n] == path_gen || path_shut[n] == path_gen) continue;
				cost = path_cost[node] + MOB_PATH_STEP;
				if (path_seen[n] == path_gen) {
					if (cost >= path_cost[n]) continue;
				} else if (!mob_cell_free(nx, ny, nz)) {
					path_shut[n] = path_gen;
					continue;
				}
				if (dirs_y[k] == 1 && mob_blocked(x, y + 2, z)) continue;
				{
					path_seen[n] = path_gen;
					path_cost[n] = cost;
					path_parent[n] = node;
					if (heap_size < MOB_PATH_HEAP) heap_push(cost + path_heuristic(nx, ny, nz, gx, gy, gz), n);
				}
			}
		}
	}
	if (!found) return 0;
	count = 0;
	for (n = goal; n != start; n = path_parent[n]) ++count;
	if (count > MOB_PATH_MAX) return 0;
	m->path_len = (u8)count;
	m->path_index = 0;
	for (n = goal, k = count - 1; n != start; n = path_parent[n], --k) {
		node_cell(n, &x, &y, &z);
		m->path[k][0] = x;
		m->path[k][1] = y;
		m->path[k][2] = z;
	}
	return 1;
}

/* Requests a path to a cell. Searches are limited per frame, so a refused request is retried soon. */
static int mob_rand_int(int n);
static Mob *mob_spawn(int kind, f32 x, f32 y, f32 z);
static void mob_witch_throw(Mob *m, f32 ticks, f32 dist_sq);

static int mob_village_day(void)
{
	f32 phase = day_phase();
	return (phase < 0.5225f || phase > 0.9775f) && weather_rain() < 0.2f;
}

static int mob_under_sky(const Mob *m)
{
	int x = floor_to_int(m->x), z = floor_to_int(m->z);
	const WorldChunk *chunk = find_chunk(chunk_coordinate(x), chunk_coordinate(z));
	return chunk && floor_to_int(m->y + 0.1f) >= chunk->sky_open[x - chunk->chunk_x * CHUNK_SIZE][z - chunk->chunk_z * CHUNK_SIZE];
}

/* The home area of a villager or a village's golem: six tenths of the way out from the middle. */
static int mob_outside_home(const Mob *m, f32 x, f32 z)
{
	const Village *v;
	f32 dx, dz, reach;
	if (m->kind != MOB_VILLAGER && !(m->kind == MOB_IRON_GOLEM && !m->tame)) return 0;
	v = village_near(m->x, m->y, m->z, 32);
	if (!v) return 0;
	dx = x - v->x;
	dz = z - v->z;
	reach = (f32)v->radius * 0.6f;
	return dx * dx + dz * dz > reach * reach;
}

/* PathNavigate.isDirectPathBetweenPoints: level ground all the way, wide enough for the mob */
static int path_direct(f32 x0, f32 z0, int x1, int y, int z1, f32 hw)
{
	f32 dx = x1 + 0.5f - x0, dz = z1 + 0.5f - z0;
	int n = (int)(fmaxf(fabsf(dx), fabsf(dz)) * 2.0f) + 1, i, cx, cz, lx = 0, lz = 0, hx = 0, hz = 0;
	for (i = 1; i <= n; ++i) {
		f32 t = (f32)i / (f32)n, x = x0 + dx * t, z = z0 + dz * t;
		int ax = floor_to_int(x - hw), bx = floor_to_int(x + hw), az = floor_to_int(z - hw), bz = floor_to_int(z + hw);
		if (i > 1 && ax == lx && bx == hx && az == lz && bz == hz) continue;
		lx = ax; hx = bx; lz = az; hz = bz;
		for (cx = ax; cx <= bx; ++cx)
			for (cz = az; cz <= bz; ++cz)
				if (!mob_cell_free(cx, y, cz)) return 0;
	}
	return 1;
}

/* PathNavigate.pathFollow walks straight to the farthest point it can. The search only knows four directions, so without this a mob zigzags from cell to cell. */
static void path_straighten(Mob *m)
{
	f32 x = m->x, z = m->z, hw = fminf(mob_half_width(m), 0.49f);
	int from = 0, out = 0, y = floor_to_int(m->y + 0.01f);
	while (from < m->path_len) {
		int k, next = from;
		for (k = from; k < m->path_len && m->path[k][1] == y; ++k) {
			if (k > from && !path_direct(x, z, m->path[k][0], y, m->path[k][2], hw)) break;
			next = k;
		}
		memmove(m->path[out], m->path[next], sizeof m->path[0]);
		x = m->path[out][0] + 0.5f;
		z = m->path[out][2] + 0.5f;
		y = m->path[out][1];
		++out;
		from = next + 1;
	}
	m->path_len = (u8)out;
}

static void mob_path_to(Mob *m, int gx, int gy, int gz)
{
	int sx = floor_to_int(m->x), sy = floor_to_int(m->y + 0.01f), sz = floor_to_int(m->z);
	if (searches_left <= 0) {
		/* goes on along the path it has until its turn comes: dropping it made a hunter turn away and back again */
		m->goal[0] = MOB_NO_GOAL;
		m->think = 1.0f;
		return;
	}
	m->path_len = 0;
	m->path_index = 0;
	--searches_left;
	m->goal[0] = gx;
	m->goal[1] = gy;
	m->goal[2] = gz;
	path_through_doors = m->kind == MOB_VILLAGER && (mob_village_day() || mob_under_sky(m));
	TIME_UPDATE(UPD_PATH, if (find_path(m, sx, sy, sz, gx, gy, gz)) path_straighten(m));
	path_through_doors = 0;
}

/* Random standable cell a few blocks away. */
static int mob_pick_cell(const Mob *m, int *gx, int *gy, int *gz)
{
	int bx = floor_to_int(m->x), by = floor_to_int(m->y), bz = floor_to_int(m->z), tries;
	for (tries = 0; tries < 3; ++tries) {
		int x = bx + (int)((mob_rand() * 2.0f - 1.0f) * MOB_WANDER_RANGE);
		int z = bz + (int)((mob_rand() * 2.0f - 1.0f) * MOB_WANDER_RANGE);
		if (!mob_outside_home(m, (f32)x, (f32)z) && mob_ground(x, by, z, gy)) {
			*gx = x;
			*gz = z;
			return 1;
		}
	}
	return 0;
}

/* Picks a cell on the far side of the player. Without a route the mob steers straight away. */
static void mob_flee(Mob *m, f32 px, f32 pz)
{
	f32 dx = m->x - px, dz = m->z - pz;
	f32 len = sqrtf(dx * dx + dz * dz);
	int gx, gy, gz;
	if (len < 0.01f) {
		dx = 1.0f;
		dz = 0.0f;
		len = 1.0f;
	}
	gx = floor_to_int(m->x + dx / len * MOB_FLEE_RANGE);
	gz = floor_to_int(m->z + dz / len * MOB_FLEE_RANGE);
	gy = floor_to_int(m->y);
	if (mob_ground(gx, gy, gz, &gy)) mob_path_to(m, gx, gy, gz);
	else m->path_len = 0;
}

/* Chooses the next goal. Runs every few ticks, so the cost stays small for all mobs. */
static int mob_line_clear(f32 x0, f32 y0, f32 z0, f32 x1, f32 y1, f32 z1);
int mob_is_monster(int kind);

/* EntitySpider: the light it stands in, by the sun as it is now, against a brightness of 0.5. */
static int mob_bright_spider(const Mob *m)
{
	int x = floor_to_int(m->x), y = floor_to_int(m->y + 0.5f), z = floor_to_int(m->z), sky, block;
	if (m->kind != MOB_SPIDER && m->kind != MOB_CAVE_SPIDER) return 0;
	sky = light_level_at(LIGHT_SKY, x, y, z) - sky_dim;
	block = light_level_at(LIGHT_BLOCK, x, y, z);
	return (sky > block ? sky : block) >= MOB_SPIDER_LIGHT;
}

/* Which hostiles must see the player to go after them. */
static int mob_needs_sight(int kind)
{
	return kind == MOB_ZOMBIE || kind == MOB_SKELETON || kind == MOB_CREEPER || kind == MOB_WITCH || kind == MOB_BLAZE;
}

/* EntityEnderman.shouldAttackPlayer: the player's look passes within a hair of the enderman's middle, and nothing blocks the line. */
static int mob_stared_at(const Mob *m, f32 px, f32 py, f32 pz)
{
	f32 look[3] = { sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch) };
	f32 eye = py + PLAYER_EYE_HEIGHT, to[3] = { m->x - px, m->y + 1.45f - eye, m->z - pz }, d = sqrtf(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
	if (d < 0.01f) return 1;
	if ((look[0] * to[0] + look[1] * to[1] + look[2] * to[2]) / d <= 1.0f - 0.025f / d) return 0;
	return mob_line_clear(px, eye, pz, m->x, m->y + 1.45f, m->z);
}


static int ridden_mob = -1;

static int mob_rand_int(int n);
static f32 horse_health_roll(void) { return 15.0f + (f32)mob_rand_int(8) + (f32)mob_rand_int(9); }
static f32 horse_jump_roll(void) { return 0.4f + mob_rand() * 0.2f + mob_rand() * 0.2f + mob_rand() * 0.2f; }
static f32 horse_speed_roll(void) { return (0.45f + mob_rand() * 0.3f + mob_rand() * 0.3f + mob_rand() * 0.3f) * 0.25f; }

static ItemStack packs[PACK_MAX][PACK_SLOTS];
static u8 pack_used[PACK_MAX];

/* EntityHorse.onSpawnWithEgg: donkeys and mules are slower and jump less, the undead have fifteen health, and none of them has a coat or markings. */
static void horse_set_type(Mob *m, int type)
{
	m->horse_type = (u8)type;
	if (type == HORSE_HORSE) return;
	m->variant = m->marking = 0;
	if (type >= HORSE_ZOMBIE) {
		m->health = m->max_health = 15.0f;
		m->run_speed = 0.2f;
	} else {
		m->run_speed = 0.175f;
		m->jump_strength = 0.5f;
	}
}

/* Animals that breed, and the items that put them in love: EntityAnimal.isBreedingItem. */
static int mob_breedable(int kind)
{
	return kind == MOB_PIG || kind == MOB_COW || kind == MOB_MUSHROOM_COW || kind == MOB_SHEEP || kind == MOB_CHICKEN || kind == MOB_HORSE || kind == MOB_WOLF || kind == MOB_OCELOT;
}

/* ItemFood.isWolfsFavoriteMeat */
static int mob_wolf_meat(int item)
{
	return item == ITEM_RAW_PORKCHOP || item == ITEM_COOKED_PORKCHOP || item == ITEM_RAW_BEEF || item == ITEM_COOKED_BEEF || item == ITEM_RAW_CHICKEN || item == ITEM_COOKED_CHICKEN || item == ITEM_ROTTEN_FLESH;
}

static int mob_fish(int item)
{
	return item == ITEM_RAW_COD || item == ITEM_RAW_SALMON || item == ITEM_CLOWNFISH || item == ITEM_PUFFERFISH;
}

/* Wolves, cats and horses only breed once they belong to the player, and never while sitting. */
static int mob_can_love(const Mob *m)
{
	/* a horse must also be a horse or a donkey, at full health and not ridden */
	if (m->kind == MOB_HORSE) return m->tame && m->horse_type <= HORSE_DONKEY && m->health >= m->max_health && !(ridden_mob >= 0 && m == &mobs[ridden_mob]);
	return (m->kind != MOB_WOLF && m->kind != MOB_OCELOT) || (m->tame && !m->sitting);
}

static int mob_breeding_item(int kind, int item)
{
	switch (kind) {
	case MOB_PIG: return item == ITEM_CARROT;
	case MOB_COW: case MOB_MUSHROOM_COW: case MOB_SHEEP: return item == ITEM_WHEAT;
	case MOB_CHICKEN: return item == ITEM_WHEAT_SEEDS || item == ITEM_MELON_SEEDS || item == ITEM_PUMPKIN_SEEDS || item == ITEM_NETHER_WART;
	case MOB_HORSE: return item == ITEM_GOLDEN_APPLE || item == ITEM_GOLDEN_CARROT;
	case MOB_WOLF: return mob_wolf_meat(item);
	case MOB_OCELOT: return mob_fish(item);
	default: return 0;
	}
}

/* EntityAITempt's own items: chickens only come for wheat seeds, and pigs also for the carrot on a stick */
static int mob_tempting_item(int kind, int item)
{
	if (kind == MOB_CHICKEN) return item == ITEM_WHEAT_SEEDS;
	if (kind == MOB_HORSE) return 0;
	return mob_breeding_item(kind, item) || (kind == MOB_PIG && item == ITEM_CARROT_ON_A_STICK);
}

/* AITempt follows the food at its own speed: pig 1.2, cow 1.25, sheep 1.1, against a wander speed of 1. A baby follows its parent at 1.1. */
static f32 mob_follow_scale(const Mob *m)
{
	if (m->follow == 1) return m->kind == MOB_PIG ? 1.44f : (m->kind == MOB_SHEEP ? 1.21f : (m->kind == MOB_CHICKEN ? 1.0f : 1.5625f));
	if (m->follow == MOB_GOAL_FISH) return 0.36f;
	if (m->follow == MOB_GOAL_BUCK) return 2.94f; /* EntityAIRunAroundLikeCrazy 1.2 against a wander of 0.7 */
	if (m->follow == 2) return 1.21f;
	/* EntityAIWander at 0.8 */
	if (!m->follow && m->state == MOB_WANDER && (m->kind == MOB_CREEPER || m->kind == MOB_OCELOT)) return 0.64f;
	return m->kind == MOB_SNOW_GOLEM && m->has_target ? 1.5625f : 1.0f; /* AIArrowAttack closes in at 1.25 */
}

static const Mob *mob_find_mate(const Mob *m)
{
	const Mob *best = NULL;
	f32 best_d = MOB_MATE_RANGE * MOB_MATE_RANGE;
	int i;
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *o = &mobs[i];
		f32 dx = o->x - m->x, dy = o->y - m->y, dz = o->z - m->z, d2 = dx * dx + dy * dy + dz * dz;
		if (!o->active || o == m || o->dying || o->kind != m->kind || !mob_can_love(o) || o->love <= 0.0f || o->grow_age != 0.0f || d2 >= best_d) continue;
		best_d = d2;
		best = o;
	}
	return best;
}

/* EntityAIMate: after a minute... after 60 ticks side by side the pair has a baby, which grows up in 20 minutes, and both parents rest for five. The vanilla mate with the lower index, here, spawns it. */
static void mob_breed_tick(Mob *m, f32 ticks)
{
	const Mob *mate;
	Mob *other;
	if (m->grow_age != 0.0f) return;
	mate = mob_find_mate(m);
	if (!mate) {
		m->mate_time = 0.0f;
		return;
	}
	{
		f32 dx = mate->x - m->x, dz = mate->z - m->z;
		m->mate_time = dx * dx + dz * dz < 9.0f ? m->mate_time + ticks : 0.0f;
	}
	if (m->mate_time < 60.0f || m > mate) return;
	other = &mobs[mate - mobs];
	{
		Mob *child = mob_spawn(m->kind, m->x, m->y, m->z);
		if (child) {
			if (m->kind == MOB_COW) achievement_unlock(ACH_BREED_COW);
			stat_add(STAT_BRED, 1);
			child->grow_age = -MOB_GROW_TICKS;
			child->health = mob_defs[m->kind].health;
			if (m->kind == MOB_SHEEP) child->color = mob_rand() < 0.5f ? m->color : other->color;
			if (m->kind == MOB_HORSE) {
				int type = m->horse_type == other->horse_type ? m->horse_type : HORSE_MULE;
				/* the coat is a parent's four times in nine each, else a new one; the markings two in five each */
				{
					int coat = mob_rand_int(9), mark = mob_rand_int(5);
					child->variant = coat < 4 ? m->variant : (coat < 8 ? other->variant : (u8)mob_rand_int(7));
					child->marking = mark < 2 ? m->marking : (mark < 4 ? other->marking : (u8)mob_rand_int(5));
				}
				/* EntityHorse.createChild: each attribute is the mean of both parents and a fresh roll */
				child->max_health = (m->max_health + other->max_health + horse_health_roll()) / 3.0f;
				child->jump_strength = (m->jump_strength + other->jump_strength + horse_jump_roll()) / 3.0f;
				child->run_speed = (m->run_speed + other->run_speed + horse_speed_roll()) / 3.0f;
				child->health = child->max_health;
				child->horse_type = (u8)type;
				if (type != HORSE_HORSE) child->variant = child->marking = 0;
			}
			/* a pet's young belong to the player too */
			if (m->kind == MOB_WOLF) {
				child->tame = 1;
				child->health = 20.0f;
				child->collar = m->collar;
			}
			if (m->kind == MOB_OCELOT) {
				child->tame = 1;
				child->variant = m->variant;
			}
		}
	}
	if (survival_active) spawn_entity_xp(m->x, m->y + 0.3f, m->z, 1 + mob_rand_int(7)); /* EntityAnimal: 1 to 7 */
	m->grow_age = other->grow_age = MOB_BREED_COOLDOWN;
	m->love = other->love = 0.0f;
	m->mate_time = other->mate_time = 0.0f;
}

/* The passive goals that come before wandering: look for a mate while in love, follow the food in the player's hand, and a baby stays close to an adult of its kind. Returns 1 when one of them owns the path this think. */
static int mob_social(Mob *m, f32 px, f32 py, f32 pz, f32 dist_sq)
{
	int gx, gy, gz;
	if (!mob_breedable(m->kind) || (m->state == MOB_FLEE && m->timer > 0.0f)) return 0;
	if (m->love > 0.0f && m->grow_age == 0.0f) {
		const Mob *mate = mob_find_mate(m);
		if (mate) {
			gx = floor_to_int(mate->x);
			gy = floor_to_int(mate->y);
			gz = floor_to_int(mate->z);
			if (m->goal[0] != gx || m->goal[1] != gy || m->goal[2] != gz) mob_path_to(m, gx, gy, gz);
			m->follow = 3;
			m->state = MOB_WANDER;
			return 1;
		}
	}
	if (dist_sq < MOB_TEMPT_RANGE * MOB_TEMPT_RANGE && m->kind != MOB_WOLF && m->kind != MOB_OCELOT && mob_tempting_item(m->kind, hand_item())) {
		m->follow = 1;
		m->state = MOB_CHASE;
		if (dist_sq > 6.25f) {
			gx = floor_to_int(px);
			gy = floor_to_int(py);
			gz = floor_to_int(pz);
			if (m->goal[0] != gx || m->goal[1] != gy || m->goal[2] != gz) mob_path_to(m, gx, gy, gz);
		} else {
			m->path_len = 0;
			m->goal[0] = MOB_NO_GOAL;
		}
		return 1;
	}
	if (mobs_is_baby(m)) {
		const Mob *parent = NULL;
		f32 best = MOB_MATE_RANGE * MOB_MATE_RANGE;
		int i;
		for (i = 0; i < MOB_MAX; ++i) {
			const Mob *o = &mobs[i];
			f32 dx = o->x - m->x, dy = o->y - m->y, dz = o->z - m->z, d2 = dx * dx + dy * dy + dz * dz;
			if (!o->active || o->dying || o->kind != m->kind || mobs_is_baby(o) || d2 >= best) continue;
			best = d2;
			parent = o;
		}
		if (parent && best > 9.0f) {
			gx = floor_to_int(parent->x);
			gy = floor_to_int(parent->y);
			gz = floor_to_int(parent->z);
			if (m->goal[0] != gx || m->goal[1] != gy || m->goal[2] != gz) mob_path_to(m, gx, gy, gz);
			m->follow = 2;
			m->state = MOB_WANDER;
			return 1;
		}
	}
	if (m->follow) {
		m->follow = 0;
		m->path_len = 0;
		m->goal[0] = MOB_NO_GOAL;
		if (m->state == MOB_CHASE || m->state == MOB_WANDER) {
			m->state = MOB_IDLE;
			m->timer = mob_idle_ticks();
		}
	}
	return 0;
}

/* ---- wolves and cats ---- */

#define WOLF_ANGER 1.0e9f /* an angry wolf stays angry */

static int mob_box_solid(f32 x, f32 y, f32 z, f32 hw, f32 h);

static void mob_halt(Mob *m)
{
	m->path_len = 0;
	m->path_index = 0;
	m->goal[0] = MOB_NO_GOAL;
}

static void mob_path_near(Mob *m, f32 x, f32 y, f32 z)
{
	int gx = floor_to_int(x), gy = floor_to_int(y), gz = floor_to_int(z);
	if (m->goal[0] != gx || m->goal[1] != gy || m->goal[2] != gz || m->path_index >= m->path_len) mob_path_to(m, gx, gy, gz);
}

/* Entity status 7 and 6: hearts when a taming takes, smoke when it does not. */
static void mob_tame_effect(const Mob *m, int success)
{
	int k;
	for (k = 0; k < 7; ++k) {
		f32 x = m->x + (mob_rand() * 2.0f - 1.0f) * mob_half_width(m), y = m->y + 0.5f + mob_rand() * mob_box_height(m), z = m->z + (mob_rand() * 2.0f - 1.0f) * mob_half_width(m);
		if (success) spawn_heart(x, y, z);
		else spawn_smoke(x, y, z, mob_gauss() * 0.02f, mob_gauss() * 0.02f, mob_gauss() * 0.02f, 1.0f);
	}
}

/* EntityVillager.generateRandomParticles for entity status 12, 13 and 14: five hearts, thunder clouds or green sparks. */
enum { VILLAGER_LOVES, VILLAGER_ANGRY, VILLAGER_HAPPY };
static void mob_villager_shows(const Mob *m, int mood)
{
	int k;
	for (k = 0; k < 5; ++k) {
		f32 x = m->x + (mob_rand() * 2.0f - 1.0f) * mob_half_width(m), y = m->y + 1.0f + mob_rand() * mob_box_height(m), z = m->z + (mob_rand() * 2.0f - 1.0f) * mob_half_width(m);
		if (mood == VILLAGER_LOVES) spawn_heart(x, y, z);
		else if (mood == VILLAGER_ANGRY) spawn_angry(x, y, z);
		else spawn_happy(x, y, z, mob_gauss() * 0.02f, mob_gauss() * 0.02f, mob_gauss() * 0.02f);
	}
}

void mobs_villager_pleased(int id)
{
	int i;
	for (i = 0; i < MOB_MAX; ++i)
		if (mobs[i].active && !mobs[i].dying && mobs[i].kind == MOB_VILLAGER && (mobs[i].color | mobs[i].marking << 8) == id) mob_villager_shows(&mobs[i], VILLAGER_HAPPY);
}

/* EntityVillager.useRecipe and func_110297_a_: a yes for a trade made, and a yes or no, at most one a second, as what is offered changes. */
void mobs_villager_answers(int id, int yes, int made)
{
	int i;
	for (i = 0; i < MOB_MAX; ++i) {
		Mob *m = &mobs[i];
		if (!m->active || m->dying || m->kind != MOB_VILLAGER || (m->color | m->marking << 8) != id) continue;
		if (!made && m->sound_time <= -mob_talk_interval(MOB_VILLAGER) + 20.0f) return;
		m->sound_time = -mob_talk_interval(MOB_VILLAGER);
		mob_say(m, yes ? SOUND_MOB_SPECIAL : SOUND_MOB_SPECIAL_BIG);
		return;
	}
}

/* Those that go for another mob that has hit them; the rest only ever mind the player. */
static int mob_brawls(int kind)
{
	return kind == MOB_ZOMBIE || kind == MOB_SPIDER || kind == MOB_CAVE_SPIDER || kind == MOB_PIGZOMBIE;
}

static Mob *mob_prey_of(Mob *m)
{
	Mob *o;
	f32 dx, dz;
	if (!m->prey) return NULL;
	o = &mobs[m->prey - 1];
	dx = o->x - m->x;
	dz = o->z - m->z;
	if (!o->active || o->dying || o->tame || o->kind != m->prey_kind || dx * dx + dz * dz > 24.0f * 24.0f) {
		m->prey = 0;
		return NULL;
	}
	return o;
}

static void mob_set_prey(Mob *m, const Mob *o)
{
	m->prey = (u8)(o - mobs + 1);
	m->prey_kind = o->kind;
	m->think = 0.0f;
}

void mobs_pets_attack(const Mob *victim)
{
	int i;
	/* EntityAIOwnerHurtTarget and OwnerHurtByTarget: tamed wolves leave creepers, ghasts and tamed animals alone */
	if (victim->dying || victim->tame || victim->kind == MOB_CREEPER || victim->kind == MOB_GHAST) return;
	for (i = 0; i < MOB_MAX; ++i) {
		Mob *w = &mobs[i];
		f32 dx = w->x - player_x, dz = w->z - player_z;
		if (!w->active || w == victim || w->kind != MOB_WOLF || !w->tame || w->sitting || w->dying || dx * dx + dz * dz > 256.0f) continue;
		mob_set_prey(w, victim);
	}
}

/* EntityWolf.attackEntityFrom by a player: the wolf and the untamed wolves round it turn on them. */
static void mob_anger_wolves(const Mob *m)
{
	int i;
	if (!survival_active || survival_peaceful) return;
	for (i = 0; i < MOB_MAX; ++i) {
		Mob *o = &mobs[i];
		f32 dx = o->x - m->x, dy = o->y - m->y, dz = o->z - m->z;
		if (!o->active || o->dying || o->kind != MOB_WOLF || o->tame || dx * dx + dy * dy + dz * dz > 256.0f) continue;
		o->anger = WOLF_ANGER;
		o->prey = 0;
		o->think = 0.0f;
	}
}

/* EntityAIFollowOwner: a pet left far behind with no way through turns up on the edge of the 5 by 5 round the player. */
static void mob_pet_teleport(Mob *m, f32 px, f32 py, f32 pz)
{
	int bx = floor_to_int(px) - 2, by = floor_to_int(py), bz = floor_to_int(pz) - 2, i, k;
	f32 hw = mob_half_width(m), h = mob_box_height(m);
	for (i = 0; i <= 4; ++i) {
		for (k = 0; k <= 4; ++k) {
			f32 x = (f32)(bx + i) + 0.5f, z = (f32)(bz + k) + 0.5f;
			if (i > 0 && i < 4 && k > 0 && k < 4) continue;
			if (mob_box_solid(x, (f32)by, z, hw, h) || !mob_box_solid(x, (f32)by - 1.0f, z, hw, 0.9f)) continue;
			m->x = x;
			m->y = (f32)by;
			m->z = z;
			m->vy = 0.0f;
			m->fall_peak = m->y;
			mob_halt(m);
			return;
		}
	}
}

/* A wild ocelot: EntityAITempt towards a fish as long as the player keeps still close by, and otherwise EntityAIAvoidEntity. */
static int mob_cat_perch(Mob *m);

static int mob_wild_cat_think(Mob *m, f32 px, f32 py, f32 pz, f32 dist_sq)
{
	if (m->scared <= 0.0f && dist_sq < 100.0f && mob_fish(hand_item())) {
		int tempted = m->follow == MOB_GOAL_FISH;
		f32 mx = px - m->tempt[0], mz = pz - m->tempt[1];
		if (tempted && dist_sq < 36.0f && (mx * mx + mz * mz > 0.01f || fabsf(wrap_angle(yaw - m->tempt[2])) > 0.0873f || fabsf(pitch - m->tempt[3]) > 0.0873f)) {
			m->scared = 100.0f;
		} else {
			if (!tempted || dist_sq >= 36.0f) {
				m->tempt[0] = px;
				m->tempt[1] = pz;
			}
			m->tempt[2] = yaw;
			m->tempt[3] = pitch;
			m->follow = MOB_GOAL_FISH;
			m->state = MOB_CHASE;
			if (dist_sq > 6.25f) mob_path_near(m, px, py, pz);
			else mob_halt(m);
			return 1;
		}
	}
	if (dist_sq < 256.0f) {
		m->follow = dist_sq < 49.0f ? MOB_GOAL_BOLT : MOB_GOAL_SHY;
		m->state = MOB_FLEE;
		m->timer = 20.0f;
		if (m->path_index >= m->path_len) mob_flee(m, px, pz);
		return 1;
	}
	if (m->follow == MOB_GOAL_FISH || m->follow >= MOB_GOAL_SHY) {
		m->follow = 0;
		m->state = MOB_IDLE;
		m->timer = mob_idle_ticks();
		mob_halt(m);
	}
	return 0;
}

/* The goals of a wolf or ocelot that outrank breeding and wandering: sit, hunt, keep near the owner. Returns 1 when one owns this think. */
static int mob_pet_think(Mob *m, f32 px, f32 py, f32 pz, f32 dist_sq, int hostile_on)
{
	const Mob *prey;
	if (m->anger > 0.0f && (!hostile_on || m->tame)) m->anger = 0.0f;
	if (m->sitting) {
		m->perch = 0;
		mob_halt(m);
		m->prey = 0;
		m->follow = 0;
		m->state = MOB_IDLE;
		m->timer = 40.0f;
		return 1;
	}
	/* EntityAITargetNonTamed: wild wolves go for sheep, wild ocelots for chickens */
	if (!m->tame && !m->prey && m->anger <= 0.0f && m->grow_age >= 0.0f && mob_rand() * (m->kind == MOB_WOLF ? 200.0f : 750.0f) < MOB_THINK_NEAR) {
		int i, kind = m->kind == MOB_WOLF ? MOB_SHEEP : MOB_CHICKEN;
		f32 best = 256.0f;
		for (i = 0; i < MOB_MAX; ++i) {
			const Mob *o = &mobs[i];
			f32 dx = o->x - m->x, dz = o->z - m->z;
			if (!o->active || o->dying || o->kind != kind || dx * dx + dz * dz >= best) continue;
			best = dx * dx + dz * dz;
			mob_set_prey(m, o);
		}
	}
	prey = mob_prey_of(m);
	if (prey) {
		mob_path_near(m, prey->x, prey->y, prey->z);
		m->follow = MOB_GOAL_PREY;
		m->state = MOB_CHASE;
		return 1;
	}
	if (m->kind == MOB_OCELOT && !m->tame) return mob_wild_cat_think(m, px, py, pz, dist_sq);
	if (m->tame && m->love <= 0.0f) {
		/* starts past 10 blocks, stops at 2 for a wolf and 5 for a cat */
		f32 stop = m->kind == MOB_WOLF ? 2.0f : 5.0f;
		if (dist_sq > (m->follow == MOB_GOAL_OWNER ? stop * stop : 100.0f)) {
			m->follow = MOB_GOAL_OWNER;
			m->perch = 0;
			m->state = MOB_WANDER;
			mob_path_near(m, px, py, pz);
			if (m->goal[0] != MOB_NO_GOAL && !m->path_len && dist_sq >= 144.0f) mob_pet_teleport(m, px, py, pz);
			return 1;
		}
		if (m->follow == MOB_GOAL_OWNER || m->follow == MOB_GOAL_PREY) {
			m->follow = 0;
			m->state = MOB_IDLE;
			m->timer = mob_idle_ticks();
			mob_halt(m);
		}
		if (m->kind == MOB_OCELOT && mob_cat_perch(m)) return 1;
	}
	return 0;
}

static void mob_unleash(Mob *m, int drop)
{
	m->leash = LEASH_NONE;
	if (drop) spawn_entity_item(m->x, m->y + 0.3f, m->z, ITEM_LEAD, 1);
}

/* Where the lead runs to: the player's feet, or the middle of the fence cell. */
static void leash_holder(const Mob *m, f32 out[3])
{
	int k;
	if (m->leash == LEASH_POST) {
		for (k = 0; k < 3; ++k) out[k] = (f32)m->post[k] + 0.5f;
		return;
	}
	out[0] = player_x;
	out[1] = player_y - PLAYER_EYE_HEIGHT;
	out[2] = player_z;
}

/* EntityCreature.updateLeashedState: past six blocks the lead drags, past ten it breaks. */
static void mob_leash_tick(Mob *m, f32 ticks)
{
	f32 at[3], d[3], len;
	int k;
	if (m->leash == LEASH_POST && find_loaded_chunk(chunk_coordinate(m->post[0]), chunk_coordinate(m->post[2])) && !is_fence(block_at(m->post[0], m->post[1], m->post[2]))) {
		mob_unleash(m, 1);
		return;
	}
	leash_holder(m, at);
	d[0] = at[0] - m->x;
	d[1] = at[1] - m->y;
	d[2] = at[2] - m->z;
	len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	if (len > 10.0f) {
		mob_unleash(m, 1);
		return;
	}
	if (len <= 6.0f || m->sitting) return;
	for (k = 0; k < 3; ++k) {
		d[k] /= len;
		d[k] *= fabsf(d[k]) * 0.4f;
	}
	if (m->kind == MOB_SQUID || m->kind == MOB_BAT) {
		m->x += d[0] * 0.5f * ticks;
		m->y += d[1] * 0.5f * ticks;
		m->z += d[2] * 0.5f * ticks;
		return;
	}
	m->kvx += d[0] * ticks;
	m->kvz += d[2] * ticks;
	if (d[1] > 0.0f) m->vy += d[1] * ticks;
}

static int mob_leashable(const Mob *m)
{
	if (mob_is_monster(m->kind) || m->kind == MOB_VILLAGER || m->kind == MOB_BAT || m->kind == MOB_WITHER || m->kind == MOB_ENDER_DRAGON || m->kind == MOB_ENDER_CRYSTAL || m->kind == MOB_GIANT) return 0;
	return !(m->kind == MOB_HORSE && m->horse_type >= HORSE_ZOMBIE);
}

int mobs_post_use(int x, int y, int z)
{
	int i, tied = 0;
	for (i = 0; i < MOB_MAX; ++i) {
		Mob *m = &mobs[i];
		f32 dx = m->x - (x + 0.5f), dy = m->y - (y + 0.5f), dz = m->z - (z + 0.5f);
		if (!m->active || m->leash != LEASH_PLAYER || fabsf(dx) > 7.0f || fabsf(dy) > 7.0f || fabsf(dz) > 7.0f) continue;
		m->leash = LEASH_POST;
		m->post[0] = x;
		m->post[1] = y;
		m->post[2] = z;
		tied = 1;
	}
	if (tied) return 1;
	for (i = 0; i < MOB_MAX; ++i) {
		Mob *m = &mobs[i];
		if (!m->active || m->leash != LEASH_POST || m->post[0] != x || m->post[1] != y || m->post[2] != z) continue;
		mob_unleash(m, survival_active);
		tied = 1;
	}
	return tied;
}

/* ---- cats on furniture, EntityAIOcelotSit ---- */

static int cat_seat(int x, int y, int z)
{
	int b = block_at(x, y, z);
	if (block_at(x, y + 1, z) != BLOCK_AIR) return 0;
	return b == BLOCK_CHEST || b == BLOCK_FURNACE_LIT || (b == BLOCK_BED && !(bdata_get(x, y, z) & 8));
}

int mobs_cat_on(int x, int y, int z)
{
	int i;
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *m = &mobs[i];
		if (m->active && m->kind == MOB_OCELOT && (m->sitting || m->perch == 2) && floor_to_int(m->x) == x && floor_to_int(m->z) == z && floor_to_int(m->y + 0.2f) >= y && floor_to_int(m->y + 0.2f) <= y + 1) return 1;
	}
	return 0;
}

/* A tamed cat now and then picks the nearest chest, lit furnace or bed foot and sits on it. Returns 1 while it owns the path. */
static int mob_cat_perch(Mob *m)
{
	f32 dx, dz;
	if (!m->perch) {
		int x, z, bx = floor_to_int(m->x), by = floor_to_int(m->y + 0.2f), bz = floor_to_int(m->z);
		f32 best = 1.0e9f;
		if (mob_rand() > 0.0065f * MOB_THINK_NEAR / 3.0f) return 0;
		for (x = bx - 8; x < bx + 8; ++x) {
			for (z = bz - 8; z < bz + 8; ++z) {
				f32 d2 = (f32)((x - bx) * (x - bx) + (z - bz) * (z - bz));
				if (d2 >= best || !cat_seat(x, by, z)) continue;
				best = d2;
				m->perch_at[0] = x;
				m->perch_at[1] = by;
				m->perch_at[2] = z;
				m->perch = 1;
			}
		}
		if (!m->perch) return 0;
		m->perch_time = (f32)(mob_rand_int(mob_rand_int(1200) + 1200) + 1200);
	}
	m->perch_time -= MOB_THINK_NEAR;
	if (m->perch_time <= 0.0f || !cat_seat(m->perch_at[0], m->perch_at[1], m->perch_at[2])) {
		m->perch = 0;
		return 0;
	}
	dx = (f32)m->perch_at[0] + 0.5f - m->x;
	dz = (f32)m->perch_at[2] + 0.5f - m->z;
	if (dx * dx + dz * dz <= (m->perch == 2 ? 0.5f : 1.7f) && fabsf(m->y - (f32)(m->perch_at[1] + 1)) < 1.5f) {
		if (m->perch == 1) {
			/* the last step is the jump up */
			m->x += dx;
			m->z += dz;
			m->y = (f32)(m->perch_at[1] + 1);
			m->vy = 0.0f;
			m->fall_peak = m->y;
			m->perch = 2;
		}
		mob_halt(m);
		m->state = MOB_IDLE;
		m->timer = 40.0f;
		m->follow = 0;
		return 1;
	}
	m->perch = 1;
	m->state = MOB_WANDER;
	mob_path_near(m, (f32)m->perch_at[0] + 0.5f, (f32)(m->perch_at[1] + 1), (f32)m->perch_at[2] + 0.5f);
	return 1;
}

static int mob_villager_avoid(Mob *m);
static int mob_villager_think(Mob *m);
static void mob_villager_tick(Mob *m, f32 ticks);
static int mob_in_sun(int x, int y, int z)
{
	return light_level_at(LIGHT_SKY, x, y, z) >= 15;
}

/* EntityAIFleeSun: a skeleton alight under the open day sky makes for one of ten random cells with something overhead. Returns 1 while that is what it does. */
static int mob_flee_sun(Mob *m)
{
	int tries;
	if (m->burn <= 0.0f || sky_dim >= 4 || !mob_in_sun(floor_to_int(m->x), floor_to_int(m->y + 1.0f), floor_to_int(m->z))) return 0;
	if (m->state == MOB_WANDER && m->path_index < m->path_len) return 1;
	for (tries = 0; tries < 10; ++tries) {
		int x = floor_to_int(m->x) + mob_rand_int(20) - 10, z = floor_to_int(m->z) + mob_rand_int(20) - 10, y;
		if (!mob_ground(x, floor_to_int(m->y) + mob_rand_int(6) - 3, z, &y) || mob_in_sun(x, y + 1, z)) continue;
		mob_path_to(m, x, y, z);
		if (m->path_index >= m->path_len) return 0;
		m->state = MOB_WANDER;
		m->follow = 0;
		return 1;
	}
	return 0;
}

/* The cell a hunter makes for: the ground under a foe who jumps or hovers. PathFinder goes to the nearest cell it can reach; a goal in the air had no path at all here. */
static int foe_ground(int x, int y, int z)
{
	int down;
	for (down = 0; down < MOB_PATH_DY && y > 1 && !solid_at(x, y - 1, z) && !is_fluid(block_at(x, y - 1, z)); ++down) --y;
	return y;
}

static void mob_think(Mob *m, f32 px, f32 py, f32 pz, f32 dist_sq, int hostile_on)
{
	const MobDef *d = &mob_defs[m->kind];
	int gx, gy, gz;
	f32 sight = (m->kind == MOB_ZOMBIE ? MOB_ZOMBIE_SIGHT_RANGE : m->kind == MOB_SILVERFISH ? 8.0f : MOB_SIGHT_RANGE) * (1.0f + m->sight_bonus);
	int calm_spider;
	/* EntityMob: an invisible player is only seen at 7 in 100 of the range, a little further in armour */
	if (effect_amp(FX_INVIS) >= 0) {
		int i, worn = 0;
		for (i = 0; i < 4; ++i) worn += armor[i].count ? 1 : 0;
		sight *= 0.07f * (f32)(worn > 1 ? worn : 1);
	}
	calm_spider = m->state != MOB_CHASE && mob_bright_spider(m); /* one that already hunts keeps at it */
	if (m->kind == MOB_VILLAGER && mob_villager_avoid(m)) return;
	if (m->kind == MOB_VILLAGER && mob_villager_think(m)) return;
	if (m->kind == MOB_CREEPER) {
		/* EntityAIAvoidEntity: a creeper will not come within six blocks of a cat */
		int i;
		for (i = 0; i < MOB_MAX; ++i) {
			const Mob *o = &mobs[i];
			f32 dx = o->x - m->x, dy = o->y - m->y, dz = o->z - m->z;
			if (!o->active || o->dying || o->kind != MOB_OCELOT || dx * dx + dy * dy + dz * dz > 36.0f) continue;
			m->state = MOB_FLEE;
			m->timer = 20.0f;
			if (m->path_index >= m->path_len) mob_flee(m, o->x, o->z);
			return;
		}
	}
	if (m->kind == MOB_HORSE && !m->tame && ridden_mob >= 0 && m == &mobs[ridden_mob]) {
		/* an unbroken horse runs about with its rider */
		if (m->path_index >= m->path_len && mob_pick_cell(m, &gx, &gy, &gz)) mob_path_to(m, gx, gy, gz);
		m->follow = MOB_GOAL_BUCK;
		m->state = MOB_WANDER;
		return;
	}
	if (m->leash && !m->sitting) {
		/* a led mob makes for whoever or whatever holds the lead */
		f32 at[3], dx, dy, dz;
		leash_holder(m, at);
		dx = at[0] - m->x;
		dy = at[1] - m->y;
		dz = at[2] - m->z;
		m->perch = 0;
		if (dx * dx + dy * dy + dz * dz > 16.0f) {
			m->follow = MOB_GOAL_LEAD;
			m->state = MOB_WANDER;
			mob_path_near(m, at[0], at[1], at[2]);
			return;
		}
		if (m->follow == MOB_GOAL_LEAD) {
			m->follow = 0;
			m->state = MOB_IDLE;
			m->timer = mob_idle_ticks();
			mob_halt(m);
		}
	}
	if ((m->kind == MOB_WOLF || m->kind == MOB_OCELOT) && mob_pet_think(m, px, py, pz, dist_sq, hostile_on)) return;
	if (mob_social(m, px, py, pz, dist_sq)) return;
	if (m->kind == MOB_SKELETON && m->variant != 1 && mob_flee_sun(m)) return;
	/* EntityAINearestAttackableTarget and EntityMob.findPlayerToAttack: these have to see the player, and remember them for sixty ticks. Spiders, silverfish and slimes sense them through walls, as in 1.7.10. */
	if (mob_needs_sight(m->kind) && hostile_on && dist_sq < sight * sight && mob_line_clear(m->x, m->y + mob_box_height(m) * 0.85f, m->z, px, py + PLAYER_EYE_HEIGHT, pz)) m->alert_until = m->age + 60.0f;
	int after_player = (d->hostile && hostile_on && dist_sq < sight * sight && !calm_spider && (!mob_needs_sight(m->kind) || m->age < m->alert_until)) || m->anger > 0.0f;
	if (m->kind == MOB_ZOMBIE || (m->prey && mob_brawls(m->kind))) {
		/* EntityAIHurtByTarget: whoever struck it comes first. EntityAINearestAttackableTarget: with no player to go for, the nearest villager within sixteen blocks */
		Mob *prey;
		if (after_player && m->prey && m->prey_kind == MOB_VILLAGER) m->prey = 0;
		prey = mob_prey_of(m);
		if (!prey && !after_player && m->kind == MOB_ZOMBIE) {
			f32 best = 256.0f;
			int i;
			for (i = 0; i < MOB_MAX; ++i) {
				const Mob *o = &mobs[i];
				f32 dx = o->x - m->x, dz = o->z - m->z;
				if (!o->active || o->dying || o->kind != MOB_VILLAGER || dx * dx + dz * dz >= best) continue;
				best = dx * dx + dz * dz;
				mob_set_prey(m, o);
			}
			prey = mob_prey_of(m);
		}
		if (prey) {
			mob_path_near(m, prey->x, prey->y, prey->z);
			m->follow = MOB_GOAL_PREY;
			m->state = MOB_CHASE;
			return;
		}
	}
	if (after_player) {
		if (m->state == MOB_IDLE) m->turn_before_walk = 1;
		m->state = MOB_CHASE;
		gx = floor_to_int(px);
		gz = floor_to_int(pz);
		gy = foe_ground(gx, floor_to_int(py), gz);
		if (m->goal[0] != gx || m->goal[1] != gy || m->goal[2] != gz) mob_path_to(m, gx, gy, gz);
		return;
	}
	if (m->state == MOB_CHASE) {
		m->state = MOB_IDLE;
		m->path_len = 0;
		m->goal[0] = MOB_NO_GOAL;
		m->timer = mob_idle_ticks();
	}
	if (m->path_index < m->path_len) return;
	if (m->state == MOB_FLEE && m->timer > 0.0f) {
		mob_flee(m, px, pz);
		return;
	}
	if (m->state == MOB_FLEE || m->state == MOB_WANDER) {
		m->state = MOB_IDLE;
		m->timer = mob_idle_ticks();
	}
	if (m->timer > 0.0f) return;
	m->state = MOB_WANDER;
	m->turn_before_walk = 1;
	if (mob_pick_cell(m, &gx, &gy, &gz)) {
		mob_path_to(m, gx, gy, gz);
	} else {
		m->state = MOB_IDLE;
		m->timer = 20.0f;
	}
}

static int mob_box_solid(f32 x, f32 y, f32 z, f32 hw, f32 h);

#define PIG_RIDE_SPEED 0.3f /* EntityAIControlledByPlayer top forward input */
#define PIG_SEAT 0.675f /* three quarters of the pig's height */
#define PIG_SEAT_EYE 1.12f /* rider's eye above the seat */
#define HORSE_SEAT 1.2f /* three quarters of the horse's height */

static f32 ride_speed, boost_time, boost_length;
static int boosting;

/* A mover whose box lies in a block (a block placed on it, a spawn in rock) is pushed out to the nearest free spot, sideways first and then up, as Entity.pushOutOfBlocks does. Without it a stuck mover walked freely through every wall. Returns 1 when it is free afterwards. */
static int mob_unstick(Mob *m, f32 hw, f32 h)
{
	static const f32 dir[8][2] = { {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {0.7f, 0.7f}, {-0.7f, 0.7f}, {0.7f, -0.7f}, {-0.7f, -0.7f} };
	f32 r, lift;
	int k;
	for (r = 0.15f; r <= 2.0f; r += 0.25f)
		for (k = 0; k < 8; ++k) {
			f32 nx = m->x + dir[k][0] * r, nz = m->z + dir[k][1] * r;
			if (!mob_box_solid(nx, m->y + 0.001f, nz, hw, h)) {
				m->x = nx;
				m->z = nz;
				return 1;
			}
		}
	for (lift = 0.25f; lift <= 3.0f; lift += 0.25f)
		if (!mob_box_solid(m->x, m->y + lift, m->z, hw, h)) {
			m->y += lift;
			m->vy = 0.0f;
			return 1;
		}
	return 0;
}

static int mob_step_once(Mob *m, f32 dx, f32 dz);

/* Moves by (dx, dz) in pieces of at most a quarter block, so a long frame or a hard shove cannot jump a mover over a wall. */
static int mob_step(Mob *m, f32 dx, f32 dz)
{
	f32 longest = fabsf(dx) > fabsf(dz) ? fabsf(dx) : fabsf(dz);
	int n = (int)(longest / 0.25f) + 1, i, moved = 0;
	for (i = 0; i < n; ++i) moved |= mob_step_once(m, dx / (f32)n, dz / (f32)n);
	return moved;
}

/* Moves by (dx, dz), with the whole hit box against the blocks, not just its middle. A blocked axis stops and the other slides on. A one block ledge is cleared by a jump, and the move waits in the air. Spiders climb walls. Returns 0 when nothing moved. */
static int mob_step_once(Mob *m, f32 dx, f32 dz)
{
	f32 hw = mob_half_width(m), h = mob_box_height(m) - 0.002f, y = m->y + 0.001f;
	int stuck = mob_box_solid(m->x, y, m->z, hw, h);
	if (stuck && mob_unstick(m, hw, h)) {
		y = m->y + 0.001f;
		stuck = mob_box_solid(m->x, y, m->z, hw, h);
	}
	/* a walker does not step into a fluid it is not already in */
	if ((ridden_mob < 0 || m != &mobs[ridden_mob]) && is_fluid(block_at(floor_to_int(m->x + dx), floor_to_int(m->y), floor_to_int(m->z + dz))) && !is_fluid(block_at(floor_to_int(m->x), floor_to_int(m->y), floor_to_int(m->z)))) return 0;
	if (stuck || !mob_box_solid(m->x + dx, y, m->z + dz, hw, h)) {
		m->x += dx;
		m->z += dz;
		return 1;
	}
	if ((m->kind == MOB_SPIDER || m->kind == MOB_CAVE_SPIDER)) {
		m->climbing = 1; /* climb the wall, the horizontal move waits for the top */
		return 1;
	}
	if (is_climbable(block_at(floor_to_int(m->x), floor_to_int(m->y), floor_to_int(m->z)))) {
		m->climbing = 1; /* pressed against a ladder or vines it goes up them */
		return 1;
	}
	if (!mob_box_solid(m->x + dx, y + 1.0f, m->z + dz, hw, h)) {
		if (m->on_ground) m->vy = MOB_JUMP_VEL;
		return 1;
	}
	{
		int moved = 0;
		if (dx != 0.0f && !mob_box_solid(m->x + dx, y, m->z, hw, h)) { m->x += dx; moved = 1; }
		if (dz != 0.0f && !mob_box_solid(m->x, y, m->z + dz, hw, h)) { m->z += dz; moved = 1; }
		return moved;
	}
}

/* Moves value toward target by a share per tick, so speed eases in and out. */
static f32 ease_toward(f32 value, f32 target, f32 ticks)
{
	return value + (target - value) * clamp_f(MOB_PACE_RATE * ticks, 0.0f, 1.0f);
}

/* True when the box of a mover standing at x, y, z overlaps a solid block. */
static int mob_box_solid(f32 x, f32 y, f32 z, f32 hw, f32 h)
{
	int x0 = floor_to_int(x - hw), x1 = floor_to_int(x + hw), y0 = floor_to_int(y), y1 = floor_to_int(y + h), z0 = floor_to_int(z - hw), z1 = floor_to_int(z + hw);
	int ix, iy, iz;
	if (y0 < 0) return 1;
	for (ix = x0; ix <= x1; ++ix) {
		for (iy = y0; iy <= y1; ++iy) {
			if (iy >= CHUNK_HEIGHT) continue;
			for (iz = z0; iz <= z1; ++iz) {
				if (is_solid(block_at(ix, iy, iz)) || block_model_hits(ix, iy, iz, x, y, z, hw, h)) return 1;
			}
		}
	}
	return 0;
}

/* Moves a free mover one axis at a time and stops each axis at solid blocks. Returns a mask of the axes that were blocked, 1 x, 2 y, 4 z. */
static int mob_fly_move(Mob *m, f32 dx, f32 dy, f32 dz)
{
	f32 hw = mob_half_width(m), h = mob_box_height(m);
	int blocked = 0;
	/* A mover that starts inside a block (spawned in a wall) may leave it. */
	int stuck = mob_box_solid(m->x, m->y, m->z, hw, h);
	if (stuck && mob_unstick(m, hw, h)) stuck = mob_box_solid(m->x, m->y, m->z, hw, h);
	if (stuck || !mob_box_solid(m->x + dx, m->y, m->z, hw, h)) m->x += dx;
	else if (dx != 0.0f) blocked |= 1;
	if (stuck || !mob_box_solid(m->x, m->y + dy, m->z, hw, h)) m->y += dy;
	else if (dy != 0.0f) blocked |= 2;
	if (stuck || !mob_box_solid(m->x, m->y, m->z + dz, hw, h)) m->z += dz;
	else if (dz != 0.0f) blocked |= 4;
	return blocked;
}

static int mob_water_at(int x, int y, int z)
{
	int block = block_at(x, y, z);
	return is_fluid(block) && fluid_kind(block) == FLUID_WATER;
}

/* EntitySquid.onLivingUpdate and updateEntityActionState. The thrust restarts each time the tentacles finish their stroke, then fades, and the squid steers by the random vector. Out of water it drops and flops. */
static void mob_squid_tick(Mob *m, f32 t, f32 dist_sq)
{
	const MobDef *d = &mob_defs[m->kind];
	f32 tent = m->sq_tentacle;
	int in_water = mob_water_at(floor_to_int(m->x), floor_to_int(m->y + d->height * 0.5f), floor_to_int(m->z));
	m->sq_rot += m->sq_rot_speed * t;
	if (m->sq_rot > MOB_TWO_PI) {
		m->sq_rot -= MOB_TWO_PI;
		if (mob_rand() < 0.1f) m->sq_rot_speed = 1.0f / (mob_rand() + 1.0f) * 0.2f;
	}
	m->idle_time = dist_sq < 32.0f * 32.0f ? 0.0f : m->idle_time + t;
	if (in_water) {
		f32 hor, target;
		int zero = m->rvec[0] == 0.0f && m->rvec[1] == 0.0f && m->rvec[2] == 0.0f;
		if (m->sq_rot < MOB_PI) {
			f32 f = m->sq_rot / MOB_PI;
			tent = sinf(f * f * MOB_PI) * MOB_PI * 0.25f;
			if (f > 0.75f) {
				m->sq_speed = 1.0f;
				m->sq_spin_speed = 1.0f;
			} else {
				m->sq_spin_speed *= powf(0.8f, t);
			}
		} else {
			tent = 0.0f;
			m->sq_speed *= powf(0.9f, t);
			m->sq_spin_speed *= powf(0.99f, t);
		}
		if (m->idle_time > 100.0f) {
			m->rvec[0] = m->rvec[1] = m->rvec[2] = 0.0f;
		} else if (zero || mob_rand() < t / 50.0f) {
			f32 angle = mob_rand() * MOB_TWO_PI;
			m->rvec[0] = cosf(angle) * 0.2f;
			m->rvec[1] = -0.1f + mob_rand() * 0.2f;
			m->rvec[2] = sinf(angle) * 0.2f;
		}
		m->vx = m->rvec[0] * m->sq_speed;
		m->vy = m->rvec[1] * m->sq_speed;
		m->vz = m->rvec[2] * m->sq_speed;
		mob_fly_move(m, m->vx * t, m->vy * t, m->vz * t);
		hor = sqrtf(m->vx * m->vx + m->vz * m->vz);
		target = atan2f(m->vx, m->vz);
		m->body_yaw = wrap_angle(m->body_yaw + wrap_angle(target - m->body_yaw) * (1.0f - powf(0.9f, t)));
		m->yaw = m->body_yaw;
		m->sq_spin += MOB_PI * m->sq_spin_speed * 1.5f * t;
		m->sq_pitch += (-atan2f(hor, m->vy) * 57.29578f - m->sq_pitch) * (1.0f - powf(0.9f, t));
	} else {
		tent = fabsf(sinf(m->sq_rot)) * MOB_PI * 0.25f;
		m->vx = m->vz = 0.0f;
		m->vy -= 0.08f * t;
		m->vy *= powf(0.98f, t);
		if (mob_fly_move(m, 0.0f, m->vy * t, 0.0f) & 2) m->vy = 0.0f;
		m->sq_pitch += (-90.0f - m->sq_pitch) * (1.0f - powf(0.98f, t));
	}
	/* At the surface the squid flips between the two stroke formulas from one frame to the next, which snapped the tentacles back and forth; the angle now eases to whichever applies. */
	m->sq_tentacle += (tent - m->sq_tentacle) * (1.0f - powf(0.5f, t));
}

static f32 mob_sign(f32 v)
{
	return v > 0.0f ? 1.0f : (v < 0.0f ? -1.0f : 0.0f);
}

/* One 20 Hz tick of EntityBat: hang from a ceiling block, wake when the player comes within four blocks, otherwise flutter toward a random target. */
static void mob_bat_step(Mob *m, f32 px, f32 py, f32 pz)
{
	int cx = floor_to_int(m->x), cy = floor_to_int(m->y), cz = floor_to_int(m->z);
	int above = is_solid(block_at(cx, cy + 1, cz));
	f32 dx = px - m->x, dy = py - m->y, dz = pz - m->z;
	if (m->hanging) {
		m->vx = m->vy = m->vz = 0.0f;
		if (!above) {
			m->hanging = 0;
			mob_say(m, SOUND_MOB_STEP);
		} else {
			m->y = (f32)cy + 1.0f - MOB_BAT_HEIGHT;
			if (dx * dx + dy * dy + dz * dz < 16.0f) {
				m->hanging = 0;
				mob_say(m, SOUND_MOB_STEP);
			}
		}
		return;
	}
	/* the end of the last tick: EntityLivingBase pulls it down after the move, and EntityBat.onUpdate brakes that. Before the move, as it was here, every bat sank. */
	m->vx *= 0.91f;
	m->vz *= 0.91f;
	m->vy = (m->vy - 0.08f) * 0.98f * 0.6f;
	if (m->has_target && (block_at((int)m->spawn_cell[0], (int)m->spawn_cell[1], (int)m->spawn_cell[2]) != BLOCK_AIR || m->spawn_cell[1] < 1.0f)) m->has_target = 0;
	if (m->has_target) {
		f32 tx = m->spawn_cell[0] + 0.5f - m->x, ty = m->spawn_cell[1] + 0.1f - m->y, tz = m->spawn_cell[2] + 0.5f - m->z;
		if (tx * tx + ty * ty + tz * tz < 4.0f) m->has_target = 0;
	}
	if (!m->has_target || mob_rand() < 1.0f / 30.0f) {
		m->spawn_cell[0] = (f32)(cx + (int)(mob_rand() * 7.0f) - (int)(mob_rand() * 7.0f));
		m->spawn_cell[1] = (f32)(cy + (int)(mob_rand() * 6.0f) - 2);
		m->spawn_cell[2] = (f32)(cz + (int)(mob_rand() * 7.0f) - (int)(mob_rand() * 7.0f));
		m->has_target = 1;
	}
	{
		f32 tx = m->spawn_cell[0] + 0.5f - m->x, ty = m->spawn_cell[1] + 0.1f - m->y, tz = m->spawn_cell[2] + 0.5f - m->z;
		m->vx += (mob_sign(tx) * 0.5f - m->vx) * 0.1f;
		m->vy += (mob_sign(ty) * 0.7f - m->vy) * 0.1f;
		m->vz += (mob_sign(tz) * 0.5f - m->vz) * 0.1f;
	}
	m->yaw = atan2f(m->vx, m->vz);
	m->vx += sinf(m->yaw) * 0.01f;
	m->vz += cosf(m->yaw) * 0.01f;
	if (above && mob_rand() < 0.01f) m->hanging = 1;
}

static void mob_bat_tick(Mob *m, f32 t, f32 px, f32 py, f32 pz)
{
	m->tick_acc += t;
	while (m->tick_acc >= 1.0f) {
		m->tick_acc -= 1.0f;
		mob_bat_step(m, px, py, pz);
	}
	if (!m->hanging) {
		int blocked = mob_fly_move(m, m->vx * t, m->vy * t, m->vz * t);
		if (blocked & 1) m->vx = 0.0f;
		if (blocked & 2) m->vy = 0.0f;
		if (blocked & 4) m->vz = 0.0f;
	}
	m->body_yaw = wrap_angle(m->body_yaw + wrap_angle(m->yaw - m->body_yaw) * (1.0f - powf(0.7f, t)));
	/* Head: look about with the body while flying; hanging keeps whatever it had. */
	if (!m->hanging) m->head_yaw += (0.0f - m->head_yaw) * (1.0f - powf(0.8f, t));
}

/* Turns toward the next waypoint, or toward the player or away from them, and walks. */
/* Speed gain of fleeing: the square of the AIPanic speed, as the attribute is applied twice. Pig and sheep 1.25, chicken 1.4, cow 2.0. */
static f32 mob_panic_scale(int kind)
{
	switch (kind) {
	case MOB_COW: case MOB_MUSHROOM_COW: return 4.0f;
	case MOB_HORSE: return 2.9388f; /* AIPanic 1.2 against AIWander 0.7, squared */
	case MOB_CHICKEN: return 1.96f;
	case MOB_VILLAGER: return 1.0f; /* AIAvoidEntity 0.6, the pace it always walks at */
	case MOB_CREEPER: return 1.44f; /* AIAvoidEntity 1.2 within seven blocks of the cat */
	default: return 1.5625f;
	}
}

static int mob_steered; /* mob_steer has turned the mob it was last called for: mob_body then follows */

static int mob_fx_level(const Mob *m, int fx, f32 left);
static void mob_steer(Mob *m, const MobDef *d, f32 ticks, f32 px, f32 pz)
{
	f32 tx = 0.0f, tz = 0.0f, dx, dz, diff, turn, remaining, speed;
	int has_target = 0, at_foe = 0;
	mob_steered = 0;
	if (m->ranged_hold) {
		m->pace = ease_toward(m->pace, 0.0f, ticks);
		return;
	}
	while (m->path_index < m->path_len) {
		f32 wx = m->path[m->path_index][0] + 0.5f - m->x;
		f32 wz = m->path[m->path_index][2] + 0.5f - m->z;
		f32 reach = 0.3f + m->last_speed; /* a fast mob steps over a waypoint 0.3 blocks wide */
		if (wx * wx + wz * wz >= reach * reach) {
			tx = m->path[m->path_index][0] + 0.5f;
			tz = m->path[m->path_index][2] + 0.5f;
			has_target = 1;
			break;
		}
		++m->path_index;
	}
	if (!has_target) {
		if (m->state == MOB_CHASE && (m->follow == 1 || m->follow == MOB_GOAL_FISH)) {
			/* AITempt stops 2.5 blocks from the player holding the food: without a path it must not walk on into them */
			m->pace = ease_toward(m->pace, 0.0f, ticks);
			return;
		}
		if (m->state == MOB_CHASE && m->prey && mobs[m->prey - 1].active) {
			tx = mobs[m->prey - 1].x;
			tz = mobs[m->prey - 1].z;
			at_foe = 1;
		} else if (m->state == MOB_CHASE) {
			tx = px;
			tz = pz;
			at_foe = 1;
		} else if (m->state == MOB_FLEE) {
			tx = 2.0f * m->x - px;
			tz = 2.0f * m->z - pz;
		} else {
			m->pace = ease_toward(m->pace, 0.0f, ticks);
			return;
		}
	}
	dx = tx - m->x;
	dz = tz - m->z;
	if (dx * dx + dz * dz < 0.0004f) {
		m->pace = ease_toward(m->pace, 0.0f, ticks);
		return;
	}
	diff = wrap_angle(atan2f(dx, dz) - m->yaw);
	turn = clamp_f(diff, -MOB_TURN_RATE * ticks, MOB_TURN_RATE * ticks);
	m->yaw = wrap_angle(m->yaw + turn);
	mob_steered = 1;
	remaining = wrap_angle(atan2f(dx, dz) - m->yaw);
	if (at_foe && dx * dx + dz * dz < (mob_half_width(m) + 0.55f) * (mob_half_width(m) + 0.55f)) { /* just outside where the two shove each other */
		/* up against its foe, or under it: it faces it. Walking on would take it past and round again, for ever */
		m->pace = ease_toward(m->pace, 0.0f, ticks);
		return;
	}
	/* once it faces the right way it goes: waiting for a frame without any turn kept it on the spot, spinning after a foe on the move */
	if (m->turn_before_walk && fabsf(remaining) > MOB_WALK_ALIGNMENT) {
		m->pace = ease_toward(m->pace, 0.0f, ticks);
		return;
	}
	m->turn_before_walk = 0;
	m->pace = ease_toward(m->pace, 1.0f, ticks);
	speed = d->speed * ticks * m->pace * (m->state != MOB_FLEE ? mob_follow_scale(m) : m->kind == MOB_OCELOT ? (m->follow == MOB_GOAL_BOLT ? 1.77f : 0.64f) : mob_panic_scale(m->kind)) * (!mobs_is_baby(m) ? 1.0f : m->kind == MOB_ZOMBIE ? 2.25f : m->kind == MOB_PIGZOMBIE ? 1.5f : 1.0f) * (m->in_water ? 0.5f : 1.0f) * (m->anger > 0.0f && m->kind != MOB_WOLF ? (m->kind == MOB_ENDERMAN ? MOB_ENDERMAN_ANGRY : m->kind == MOB_PIGZOMBIE ? MOB_PIGZOMBIE_ANGRY : 2.0f) : 1.0f) * (m->kind == MOB_IRON_GOLEM && m->has_target ? MOB_GOLEM_CHASE_BOOST : 1.0f) * (m->drink ? 0.0f : 1.0f + 0.2f * (f32)(m->effect == 1 ? 1 : mob_fx_level(m, FX_SPEED, m->swift_time))) * (1.0f - 0.15f * (f32)mob_fx_level(m, FX_SLOWNESS, m->slow_time)); /* a drinking witch stands */
	if (fabsf(remaining) > 0.5f) speed *= fmaxf(cosf(remaining), 0.0f); /* what lies inside its turning circle it turns to first, or it would run round it for ever */
	m->last_speed = speed / ticks;
	if (mob_step(m, sinf(m->yaw) * speed, cosf(m->yaw) * speed)) {
		m->moving = 1;
		m->move_speed = speed / ticks;
	} else {
		m->path_len = 0;
		m->goal[0] = MOB_NO_GOAL;
		m->think = MOB_THINK_NEAR;
	}
}

/* Gravity, drag and landing. The move uses last tick's velocity, as Minecraft does, so a jump peaks at 1.25 blocks. Climbing spiders hold their height while they push against a wall. A landing snap moves the drawn height into lift, so it decays smoothly. */
static int mob_water_at(int x, int y, int z);
static void mob_hurt(Mob *m, f32 amount);
static int mob_rand_int(int n);

static void mob_fall(Mob *m, f32 ticks)
{
	int cx = floor_to_int(m->x), cz = floor_to_int(m->z), was_ground = m->on_ground;
	f32 vel, ny, top, hw = mob_half_width(m) * 0.95f;
	{
		const int wet = mob_water_at(cx, floor_to_int(m->y + 0.4f), cz);
		if (wet && !m->in_water && m->kind != MOB_SQUID && m->age_seen) sound_play_wet_at(1, sqrtf(m->vy * m->vy + 0.2f * m->last_speed * m->last_speed), m->x, m->y, m->z);
		m->in_water = wet;
		m->age_seen = 1;
	}
	if (was_ground || m->in_water || m->climbing || m->y > m->fall_peak) m->fall_peak = m->y;
	if (m->in_water && !m->climbing) {
		/* Mobs float: water drags the fall to 0.8 and AISwimming pushes up 0.04 on most ticks. */
		m->vy = m->vy * powf(0.8f, ticks) + 0.012f * ticks;
	}
	if (m->climbing) m->vy = MOB_CLIMB_SPEED;
	vel = m->vy;
	ny = m->y + vel * ticks;
	if (!m->climbing && !m->in_water) {
		m->vy = (m->vy - MOB_GRAVITY * ticks) * (1.0f - MOB_DRAG * ticks);
		if (m->vy < -MOB_FALL_SPEED) m->vy = -MOB_FALL_SPEED;
	}
	m->on_ground = 0;
	if (vel > 0.0f && !mob_box_solid(m->x, m->y, m->z, hw, mob_box_height(m)) && mob_box_solid(m->x, ny, m->z, hw, mob_box_height(m))) {
		m->vy = 0.0f; /* the head meets a ceiling */
		return;
	}
	if (vel <= 0.0f) {
		/* a mob stands while any part of its box is over a surface, not only its middle; slabs, stairs and the like count by their real tops */
		top = body_surface_below(m->x, m->y, m->z, hw);
		if (top >= 0.0f && ny <= top + 0.0001f) {
			if (ny > top) m->lift += ny - top;
			m->y = top;
			m->vy = 0.0f;
			m->on_ground = 1;
			if (!was_ground && !m->in_water && !m->dying && m->fall_peak - top > MOB_FALL_SAFE) spawn_landing_particles(floor_to_int(m->x), floor_to_int(top - 0.2f), floor_to_int(m->z), m->fall_peak - top);
			if (!was_ground && !m->in_water && m->kind == MOB_CREEPER && m->fall_peak > top) {
				/* EntityCreeper.fall: a drop burns some of the fuse, never to the last five ticks */
				m->fuse += floorf((m->fall_peak - top) * 1.5f);
				if (m->fuse > MOB_FUSE_TICKS - 5.0f) m->fuse = MOB_FUSE_TICKS - 5.0f;
			}
			if (!was_ground && !m->in_water && !m->dying && m->kind == MOB_HORSE && m->fall_peak - top > 1.0f) {
				/* EntityHorse.fall: half the drop, less three, hurts the horse and its rider */
				f32 cost = ceilf((m->fall_peak - top) * 0.5f - 3.0f);
				mob_say(m, SOUND_MOB_DEATH_BIG); /* mob.horse.land */
				if (cost > 0.0f) {
					if (ridden_mob >= 0 && m == &mobs[ridden_mob]) {
						damage_kind = DMG_FALL;
						hurt_player_raw(cost);
					}
					mob_hurt(m, cost);
				}
			} else if (!was_ground && !m->in_water && !m->dying && m->kind != MOB_CHICKEN && m->kind != MOB_OCELOT && m->kind != MOB_HORSE && m->kind != MOB_IRON_GOLEM && m->kind != MOB_SNOW_GOLEM && m->kind != MOB_BLAZE && m->fall_peak - top > MOB_FALL_SAFE) {
				f32 cost = ceilf(m->fall_peak - top - MOB_FALL_SAFE);
				sound_play_fall(cost > 4.0f, m->kind, m->x, m->y, m->z);
				sound_play_landing_at(block_at(floor_to_int(m->x), floor_to_int(top - 0.2f), floor_to_int(m->z)), m->x, m->y, m->z);
				if (ridden_mob >= 0 && m == &mobs[ridden_mob]) {
					if (m->fall_peak - top > 5.0f) achievement_unlock(ACH_FLY_PIG);
					damage_kind = DMG_FALL;
					hurt_player_raw(cost);
				}
				mob_hurt(m, cost);
			}
			m->fall_peak = top;
			return;
		}
	}
	m->y = ny;
}

/* Creeper blast: the shared explosion, radius twice the power, which breaks blocks and hurts everything near, as EntityCreeper.func_146077_cc. */
static void mob_explode(Mob *m)
{
	f32 x = m->x, y = m->y, z = m->z;
	m->active = 0;
	explosion_by_mob(x, y, z, m->variant ? MOB_CREEPER_POWER * 2.0f : MOB_CREEPER_POWER); /* a charged one blows twice as hard */
}

/* A mob hits the player: difficulty scaling, then the hit itself and, when it lands, the shove away from the mob. */
static int mob_hurt_from(Mob *m, f32 amount, f32 from_x, f32 from_z, int knock, int by_player);

static void mob_hit_player(const Mob *m, f32 amount)
{
	const ItemStack *blade = m->wield && m->found[4].item == m->wield ? &m->found[4] : NULL;
	int sharp = blade ? ench_level(blade, EN_SHARPNESS) : 0, knock = blade ? ench_level(blade, EN_KNOCKBACK) : 0, fire = blade ? ench_level(blade, EN_FIRE_ASPECT) : 0;
	amount += 1.25f * (f32)sharp;
	/* 1.7.10's potions: Weakness takes half a point a level off, then Strength adds 130 per cent a level */
	amount = fmaxf(0.0f, amount - 0.5f * (f32)mob_fx_level(m, FX_WEAKNESS, m->weak_time));
	amount *= 1.0f + 1.3f * (f32)(m->effect == 2 ? 1 : mob_fx_level(m, FX_STRENGTH, m->strength_time));
	stat_attacked_by(m->kind);
	if (hurt_player(difficulty_scaled_damage(amount))) {
		int i, thorns = armor_ench(EN_THORNS);
		if (knock) player_push((player_x - m->x) * 0.5f * (f32)knock / fmaxf(sqrtf((player_x - m->x) * (player_x - m->x) + (player_z - m->z) * (player_z - m->z)), 0.001f), 0.1f, (player_z - m->z) * 0.5f * (f32)knock / fmaxf(sqrtf((player_x - m->x) * (player_x - m->x) + (player_z - m->z) * (player_z - m->z)), 0.001f));
		if (fire) player_burn_ticks = fmaxf(player_burn_ticks, 80.0f * (f32)fire);
		/* EntityCaveSpider, EntitySkeleton and EntityZombie.attackEntityAsMob: what else the blow carries */
		if (m->kind == MOB_CAVE_SPIDER && world_settings.difficulty >= DIFFICULTY_NORMAL) effect_add(FX_POISON, world_settings.difficulty == DIFFICULTY_HARD ? 300 : 140, 0);
		if (m->kind == MOB_SKELETON && m->variant == 1) effect_add(FX_WITHER, 200, 0);
		if (m->kind == MOB_ZOMBIE && !m->wield && m->burn > 0.0f && mob_rand() < (f32)world_settings.difficulty * 0.3f) player_burn_ticks = fmaxf(player_burn_ticks, 40.0f * (f32)world_settings.difficulty);
		player_knockback(m->x, m->z);
		mobs_pets_attack(m);
		/* EnchantmentThorns: 15 in 100 a level to hurt the attacker for 1 to 4, at a price in durability */
		if (thorns && mob_rand() < 0.15f * (f32)thorns) {
			mob_hurt_from((Mob *)m, 1.0f + (f32)mob_rand_int(4), player_x, player_z, 0, 1);
			for (i = 0; i < 4; ++i)
				if (ench_level(&armor[i], EN_THORNS)) { armor_damage(i, 3); break; }
		}
	}
}

/* True when no solid block lies on the line between two points. */
static int mob_line_clear(f32 x0, f32 y0, f32 z0, f32 x1, f32 y1, f32 z1)
{
	f32 dx = x1 - x0, dy = y1 - y0, dz = z1 - z0;
	f32 len = sqrtf(dx * dx + dy * dy + dz * dz);
	int steps = (int)(len / 0.3f) + 1, i;
	for (i = 1; i < steps; ++i) {
		f32 t = (f32)i / (f32)steps;
		if (solid_at(floor_to_int(x0 + dx * t), floor_to_int(y0 + dy * t), floor_to_int(z0 + dz * t))) return 0;
	}
	return 1;
}

/* Ticks from one arrow to the next, share of the 15 block range away. 1.7.10 takes 20 to 60 at every difficulty, which is kept for normal; easy gives half as long again, and hard goes down to two thirds. */
static f32 skeleton_wait(f32 share)
{
	const f32 pace = world_settings.difficulty == DIFFICULTY_HARD ? 0.66f : world_settings.difficulty == DIFFICULTY_EASY ? 1.5f : 1.0f;
	return floorf((share * 40.0f + 20.0f) * pace);
}

/* EntityAIArrowAttack(this, 1.0, 20, 60, 15.0): close in until the target has been seen for 20 ticks within 15 blocks, then stand and shoot. The shot delay runs from 20 ticks up close to 60 at full range, and the arrow power is the distance share between 0.1 and 1. */
static void mob_ranged(Mob *m, f32 ticks, f32 dist_sq)
{
	const f32 range = 15.0f;
	f32 share = sqrtf(dist_sq) / range;
	int sees = mob_line_clear(m->x, m->y + SKELETON_EYE_HEIGHT, m->z, player_x, player_y, player_z);
	if (m->state != MOB_CHASE) {
		m->see_time = 0.0f;
		m->shoot_timer = -1.0f;
		m->ranged_hold = 0;
		m->aiming = 0;
		return;
	}
	m->see_time = sees ? m->see_time + ticks : 0.0f;
	m->ranged_hold = dist_sq <= range * range && m->see_time >= 20.0f;
	if (m->shoot_timer < 0.0f) {
		m->shoot_timer = skeleton_wait(share);
		return;
	}
	m->shoot_timer -= ticks;
	if (m->shoot_timer > 0.0f) return;
	if (dist_sq > range * range || !sees) {
		m->shoot_timer = -1.0f;
		return;
	}
	{
		/* EntitySkeleton.attackEntityWithRangedAttack: the bow's Power, Punch and Flame go with the arrow; a wither skeleton's arrows burn */
		Arrow *a = arrow_shoot_mob((int)(m - mobs), m->x, m->y, m->z, SKELETON_EYE_HEIGHT, player_x, player_y - PLAYER_EYE_HEIGHT, player_z, PLAYER_HEIGHT, clamp_f(share, 0.1f, 1.0f));
		int power = ench_level(&m->found[4], EN_POWER);
		if (power) a->damage += (f32)power * 0.5f + 0.5f;
		a->punch = (u8)ench_level(&m->found[4], EN_PUNCH);
		a->flame = (u8)(ench_level(&m->found[4], EN_FLAME) || m->variant == 1);
	}
	m->shoot_timer = skeleton_wait(share);
}

static void mob_hurt(Mob *m, f32 amount);
static void mob_finish_death(Mob *m);
static void mob_habits(Mob *m, f32 ticks, f32 dist_sq);
static int is_monster_egg(int block);
static int mob_pick_cell(const Mob *m, int *gx, int *gy, int *gz);
static void mob_path_to(Mob *m, int gx, int gy, int gz);
static int mob_box_solid(f32 x, f32 y, f32 z, f32 hw, f32 h);
static void mob_hit_player(const Mob *m, f32 amount);
static void mob_wither_tick(Mob *m, f32 ticks, int hostile_on);
static void mob_dragon_tick(Mob *m, f32 ticks, int hostile_on);
static f32 boss_damage(Mob *m, f32 amount, int by_player, int knock);
static int boss_ray_hit(const Mob *m, const f32 o[3], const f32 dir[3], f32 margin, f32 limit, f32 *t_out);
static void dragon_death(Mob *m, f32 ticks);
static int boss_blasting;
static void mob_equip(Mob *m);
static void mob_give(Mob *m, int slot, int item);
static void mob_ride_along(Mob *m);
static int mob_wears_gear(int kind);
static f32 mob_armour_scale(const Mob *m);
static void mob_call_help(Mob *m);
static void mob_drop_worn(const Mob *m, int item, const ItemStack *kept, int found);
/* What a pack shares, IEntityLivingData: set by the first of it, -1 while nothing is */
static int pack_zombie = -1, pack_effect = -1;
static int in_pack, restoring; /* the spawner is filling a pack; a saved mob is coming back, which brings no new company */
/* ItemArmor by material and slot, as gear[] counts them */
static const u16 gear_items[5][4] = {
	{ ITEM_LEATHER_HELMET, ITEM_LEATHER_CHESTPLATE, ITEM_LEATHER_LEGGINGS, ITEM_LEATHER_BOOTS },
	{ ITEM_CHAINMAIL_HELMET, ITEM_CHAINMAIL_CHESTPLATE, ITEM_CHAINMAIL_LEGGINGS, ITEM_CHAINMAIL_BOOTS },
	{ ITEM_IRON_HELMET, ITEM_IRON_CHESTPLATE, ITEM_IRON_LEGGINGS, ITEM_IRON_BOOTS },
	{ ITEM_GOLD_HELMET, ITEM_GOLD_CHESTPLATE, ITEM_GOLD_LEGGINGS, ITEM_GOLD_BOOTS },
	{ ITEM_DIAMOND_HELMET, ITEM_DIAMOND_CHESTPLATE, ITEM_DIAMOND_LEGGINGS, ITEM_DIAMOND_BOOTS }
};
static void mob_enderman_teleport(Mob *m);
static void mob_enderman_jump(Mob *m, f32 x, f32 y, f32 z);
static Mob *mob_spawn(int kind, f32 x, f32 y, f32 z);

/* Zombies and skeletons catch fire in open daylight, as EntityZombie.onLivingUpdate: a share of ticks ignites them for eight seconds and fire costs a heart a second. */
/* Mobs that fire and lava cannot hurt: EntityLiving.isImmuneToFire. */
static int mob_fire_proof(const Mob *m)
{
	return m->kind == MOB_BLAZE || m->kind == MOB_GHAST || m->kind == MOB_MAGMA_CUBE || m->kind == MOB_PIGZOMBIE || m->kind == MOB_WITHER || (m->kind == MOB_SKELETON && m->variant == 1);
}

/* Fire for every mob: lava sets it alight and hurts it four points every half second (Entity.setOnFireFromLava), a burning mob loses a point a second, water puts it out, and zombies and skeletons catch fire in daylight. */
static void mob_sun_burn(Mob *m, f32 ticks)
{
	if (m->fireproof_time > 0.0f) { m->burn = 0.0f; return; }
	if (m->kind == MOB_SQUID || m->kind == MOB_ENDER_CRYSTAL || m->kind == MOB_ENDER_DRAGON || mob_fire_proof(m)) {
		m->burn = 0.0f;
		return;
	}
	{
		int cx = floor_to_int(m->x), cy = floor_to_int(m->y + 0.1f), cz = floor_to_int(m->z), b = block_at(cx, cy, cz);
		if (is_fluid(b) && fluid_kind(b) == FLUID_LAVA) {
			m->burn = 300.0f; /* setFire(15) */
			m->lava_time -= ticks;
			if (m->lava_time <= 0.0f) {
				m->lava_time = 10.0f;
				mob_hurt(m, 4.0f);
				if (m->dying) return;
			}
		} else if (is_fluid(b) && fluid_kind(b) == FLUID_WATER) {
			if (m->burn > 0.0f) sound_play_doused_at(m->x, m->y, m->z);
			m->burn = 0.0f;
		} else if (b == BLOCK_FIRE) {
			/* standing in fire: alight for eight seconds and a point a second, which the burn below counts */
			m->burn = MOB_BURN_TICKS;
		}
	}
	if (weather_rains_on(floor_to_int(m->x), floor_to_int(m->y + 1.0f), floor_to_int(m->z))) {
		if (m->burn > 0.0f) sound_play_doused_at(m->x, m->y, m->z);
		m->burn = 0.0f;
		return;
	}
	if (m->burn > 0.0f) {
		f32 before = m->burn;
		m->burn -= ticks;
		if (floorf(before / 20.0f) != floorf(m->burn / 20.0f)) mob_hurt(m, 1.0f);
		return;
	}
	if (m->kind != MOB_ZOMBIE && m->kind != MOB_SKELETON) return;
	if (frame_daylight_color.r < 200) return;
	if (light_level_at(LIGHT_SKY, floor_to_int(m->x), floor_to_int(m->y + 1.0f), floor_to_int(m->z)) < 15) return;
	if (m->kind == MOB_ZOMBIE && mobs_is_baby(m)) return;
	if (mob_rand() * 30.0f >= 1.2f * ticks) return;
	if (m->gear[0] || m->found[0].item == BLOCK_PUMPKIN || m->found[0].item == BLOCK_JACK_O_LANTERN) {
		/* what is on its head wears away instead of it catching fire */
		int uses = m->gear[0] ? item_def(gear_items[m->gear[0] - 1][0])->durability : 0;
		if (uses) {
			int used = item_used(&m->found[0]) + mob_rand_int(2);
			if (used >= uses) {
				m->gear[0] = 0;
				m->gear_found &= (u8)~1u;
				memset(&m->found[0], 0, sizeof m->found[0]);
				sound_play_item_break();
			} else item_set_used(&m->found[0], used);
		}
		return;
	}
	m->burn = MOB_BURN_TICKS;
}


/* Free-moving slimes and magma cubes, EntitySlime and EntityMagmaCube. Each 20 Hz tick runs the vanilla input, and each frame moves the body by its velocity. Vanilla damps the velocity after it moves, using the ground flag it moved with, so the damping waits here for the next tick and keeps that flag in rvec[1]. */
static void mob_hopper_step(Mob *m, f32 px, f32 pz, f32 dist_sq, int hostile_on)
{
	int magma = m->kind == MOB_MAGMA_CUBE, grounded = m->on_ground, due;
	f32 size = (f32)m->size, friction, f;
	m->vx *= m->rvec[1] > 0.5f ? 0.546f : 0.91f;
	m->vz *= m->rvec[1] > 0.5f ? 0.546f : 0.91f;
	m->vy = (m->vy - 0.08f) * 0.98f;
	if (hostile_on && dist_sq < 256.0f) {
		f32 diff = wrap_angle(atan2f(px - m->x, pz - m->z) - m->yaw);
		m->yaw = wrap_angle(m->yaw + clamp_f(diff, -0.17453f, 0.17453f));
	}
	if (grounded) {
		due = m->timer <= 0.0f;
		m->timer -= 1.0f;
		if (due) {
			f32 delay = floorf(mob_rand() * 20.0f) + 10.0f;
			if (magma) delay *= 4.0f;
			if (hostile_on && dist_sq < 256.0f) delay = floorf(delay / 3.0f);
			m->timer = delay;
			m->strafe = 1.0f - mob_rand() * 2.0f;
			m->forward = size;
			m->vy = 0.42f + (magma ? size * 0.1f : 0.0f);
			m->squish_amount = 1.0f;
			mob_say_at(m, SOUND_MOB_SPECIAL, 0.8f);
		} else {
			m->strafe = m->forward = 0.0f;
		}
	}
	m->strafe *= 0.98f;
	m->forward *= 0.98f;
	friction = grounded ? 0.2f + 0.1f * size : 0.02f;
	f = sqrtf(m->strafe * m->strafe + m->forward * m->forward);
	if (f >= 0.0001f) {
		if (f < 1.0f) f = 1.0f;
		f = friction / f;
		m->vx += m->strafe * f * cosf(m->yaw) + m->forward * f * sinf(m->yaw);
		m->vz += m->forward * f * cosf(m->yaw) - m->strafe * f * sinf(m->yaw);
	}
	m->rvec[1] = grounded ? 1.0f : 0.0f;
}

static void mob_hopper_tick(Mob *m, f32 t, f32 px, f32 pz, f32 dist_sq, int hostile_on)
{
	f32 hw = mob_half_width(m), h = mob_box_height(m);
	int blocked, was_ground = m->on_ground;
	m->tick_acc += t;
	while (m->tick_acc >= 1.0f) {
		m->tick_acc -= 1.0f;
		mob_hopper_step(m, px, pz, dist_sq, hostile_on);
	}
	blocked = mob_fly_move(m, m->vx * t, 0.0f, m->vz * t);
	if (blocked & 1) m->vx = 0.0f;
	if (blocked & 4) m->vz = 0.0f;
	{
		f32 ny = m->y + m->vy * t;
		if (mob_box_solid(m->x, ny, m->z, hw, h)) {
			if (m->vy < 0.0f) {
				m->y = floorf(ny) + 1.0f;
				m->on_ground = 1;
			}
			m->vy = 0.0f;
		} else {
			m->y = ny;
			if (m->vy != 0.0f) m->on_ground = 0;
		}
		if (m->on_ground && !mob_box_solid(m->x, m->y - 0.05f, m->z, hw, h)) m->on_ground = 0;
	}
	if (m->on_ground && !was_ground) {
		int k;
		m->squish_amount = -0.5f;
		if (m->size > 2 || m->kind == MOB_MAGMA_CUBE) mob_say_at(m, SOUND_MOB_SPECIAL, 1.25f); /* makesSoundOnLand */
		/* EntitySlime.onUpdate: eight drops of itself for each size, or flames, round where it lands */
		for (k = 0; k < m->size * 8; ++k) {
			f32 angle = mob_rand() * MOB_TWO_PI, reach = (f32)m->size * 0.5f * (mob_rand() * 0.5f + 0.5f), dx = sinf(angle) * reach, dz = cosf(angle) * reach;
			if (m->kind == MOB_MAGMA_CUBE) spawn_flame(m->x + dx, m->y, m->z + dz, 0.0f, 0.0f, 0.0f);
			else spawn_item_crack(ITEM_SLIMEBALL, m->x + dx, m->y, m->z + dz, 0.0f, 0.0f, 0.0f);
		}
	}
	m->squish_amount *= powf(0.6f, t);
	m->squish += (m->squish_amount - m->squish) * (1.0f - powf(0.5f, t));
	m->body_yaw = m->yaw;
	if (m->attack_cd > 0.0f) m->attack_cd -= t;
	if (hostile_on && (m->kind == MOB_MAGMA_CUBE || m->size > 1) && m->attack_cd <= 0.0f) {
		f32 reach = 0.6f * (f32)m->size;
		if (dist_sq < reach * reach && mob_line_clear(m->x, m->y + 0.5f, m->z, px, player_y, pz)) {
			mob_hit_player(m, (f32)m->size + (m->kind == MOB_MAGMA_CUBE ? 2.0f : 0.0f));
			m->attack_cd = MOB_ATTACK_TICKS;
		}
	}
}

/* True when a ghast box can fly from its position toward a point without touching a block, sampled each block along the way. */
static int mob_ghast_course_clear(const Mob *m, f32 tx, f32 ty, f32 tz, f32 dist)
{
	f32 dx = (tx - m->x) / dist, dy = (ty - m->y) / dist, dz = (tz - m->z) / dist, hw = mob_half_width(m), h = mob_box_height(m);
	f32 i;
	for (i = 1.0f; i < dist; i += 1.0f) {
		if (mob_box_solid(m->x + dx * i, m->y + dy * i, m->z + dz * i, hw, h)) return 0;
	}
	return 1;
}

/* One tick of EntityGhast.updateEntityActionState: drift toward a waypoint, and when the player is in sight within 64 blocks wind up for 20 ticks and throw a fireball. */
static void mob_ghast_step(Mob *m, f32 px, f32 py, f32 pz, f32 dist_sq, int hostile_on)
{
	f32 dx = m->wp[0] - m->x, dy = m->wp[1] - m->y, dz = m->wp[2] - m->z, dist = sqrtf(dx * dx + dy * dy + dz * dz);
	int target = hostile_on && dist_sq < 64.0f * 64.0f;
	m->vx *= 0.91f;
	m->vy *= 0.91f;
	m->vz *= 0.91f;
	if (dist < 1.0f || dist > 60.0f) {
		m->wp[0] = m->x + (mob_rand() * 2.0f - 1.0f) * 16.0f;
		m->wp[1] = m->y + (mob_rand() * 2.0f - 1.0f) * 16.0f;
		m->wp[2] = m->z + (mob_rand() * 2.0f - 1.0f) * 16.0f;
		dx = m->wp[0] - m->x;
		dy = m->wp[1] - m->y;
		dz = m->wp[2] - m->z;
		dist = sqrtf(dx * dx + dy * dy + dz * dz);
	}
	m->course_cd -= 1.0f;
	if (m->course_cd <= 0.0f) {
		m->course_cd += floorf(mob_rand() * 5.0f) + 2.0f;
		if (dist > 0.01f && mob_ghast_course_clear(m, m->wp[0], m->wp[1], m->wp[2], dist)) {
			m->vx += dx / dist * 0.1f;
			m->vy += dy / dist * 0.1f;
			m->vz += dz / dist * 0.1f;
		} else {
			m->wp[0] = m->x;
			m->wp[1] = m->y;
			m->wp[2] = m->z;
		}
	}
	if (target) {
		f32 sx, sz, sy = m->y + mob_box_height(m) * 0.5f + 0.5f;
		m->yaw = atan2f(px - m->x, pz - m->z);
		sx = m->x + sinf(m->yaw) * 4.0f;
		sz = m->z + cosf(m->yaw) * 4.0f;
		if (mob_line_clear(m->x, sy, m->z, px, py + PLAYER_HEIGHT * 0.5f, pz)) {
			if (m->attack_counter == 10.0f) mob_say(m, SOUND_MOB_STEP);
			m->attack_counter += 1.0f;
			if (m->attack_counter == 20.0f) {
				mob_say(m, SOUND_MOB_ATTACK);
				projectile_fireball(PROJ_LARGE_FIREBALL, (int)(m - mobs), sx, sy, sz, px - sx, py + PLAYER_HEIGHT * 0.5f - sy, pz - sz);
				m->attack_counter = -40.0f;
			}
		} else if (m->attack_counter > 0.0f) {
			m->attack_counter -= 1.0f;
		}
	} else {
		m->yaw = atan2f(m->vx, m->vz);
		if (m->attack_counter > 0.0f) m->attack_counter -= 1.0f;
	}
	m->charging = m->attack_counter > 10.0f;
}

static void mob_ghast_tick(Mob *m, f32 t, f32 px, f32 py, f32 pz, f32 dist_sq, int hostile_on)
{
	int blocked;
	m->tick_acc += t;
	while (m->tick_acc >= 1.0f) {
		m->tick_acc -= 1.0f;
		mob_ghast_step(m, px, py, pz, dist_sq, hostile_on);
	}
	blocked = mob_fly_move(m, m->vx * t, m->vy * t, m->vz * t);
	if (blocked & 1) m->vx = 0.0f;
	if (blocked & 2) m->vy = 0.0f;
	if (blocked & 4) m->vz = 0.0f;
	m->body_yaw = m->yaw;
}

/* A blaze hovers: it climbs while the player is above its eye plus a random height, and falls at 0.6 of the usual rate. */
static void mob_blaze_float(Mob *m, f32 t, f32 py)
{
	m->height_timer -= t;
	if (m->height_timer <= 0.0f) {
		m->height_timer = 100.0f;
		m->height_offset = 0.5f + mob_gauss() * 3.0f;
	}
	if (m->state == MOB_CHASE && py + PLAYER_EYE_HEIGHT > m->y + 1.53f + m->height_offset) {
		m->vy += (0.3f - m->vy) * (1.0f - powf(0.7f, t));
		if (solid_at(floor_to_int(m->x), floor_to_int(m->y + mob_box_height(m) + 0.2f), floor_to_int(m->z))) m->vy = 0.0f;
	}
	if (m->vy < 0.0f) m->vy *= powf(0.6f, t);
}

/* EntityBlaze attack: melee when touching, otherwise a volley. The first count winds up for 60 ticks, then three small fireballs come 6 ticks apart, then 100 ticks of rest. */
static void mob_blaze_attack(Mob *m, f32 t, f32 px, f32 py, f32 pz, f32 dist_sq)
{
	f32 dist = sqrtf(dist_sq);
	int sees = mob_line_clear(m->x, m->y + 1.53f, m->z, px, py + PLAYER_EYE_HEIGHT, pz);
	if (m->shoot_timer > 0.0f) m->shoot_timer -= t;
	if (m->state != MOB_CHASE || !sees) return;
	if (m->attack_cd <= 0.0f && dist < 2.0f) {
		m->attack_cd = MOB_ATTACK_TICKS;
		mob_hit_player(m, mob_defs[m->kind].attack);
	} else if (dist < 30.0f && m->shoot_timer <= 0.0f) {
		m->shots++;
		if (m->shots == 1) {
			m->shoot_timer = 60.0f;
		} else if (m->shots <= 4) {
			m->shoot_timer = 6.0f;
		} else {
			m->shoot_timer = 100.0f;
			m->shots = 0;
		}
		if (m->shots > 1) {
			f32 spread = sqrtf(dist) * 0.5f, sy = m->y + mob_box_height(m) * 0.5f + 0.5f;
			mob_say(m, SOUND_MOB_ATTACK);
			projectile_fireball(PROJ_SMALL_FIREBALL, (int)(m - mobs), m->x, sy, m->z, px - m->x + mob_gauss() * spread, py + PLAYER_HEIGHT * 0.5f - sy, pz - m->z + mob_gauss() * spread);
		}
	}
}

/* Nearest hostile mob a snow golem can see within 16 blocks, or -1. */
static int mob_golem_target(const Mob *m)
{
	f32 best = 16.0f * 16.0f;
	int i, found = -1;
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *o = &mobs[i];
		f32 dx = o->x - m->x, dy = o->y - m->y, dz = o->z - m->z, d2 = dx * dx + dy * dy + dz * dz;
		if (!o->active || o->dying || o == m || !mob_is_monster(o->kind) || d2 >= best) continue;
		if (o->kind == MOB_CREEPER || o->kind == MOB_GHAST) continue; /* canAttackClass */
		best = d2;
		found = i;
	}
	return found;
}

/* EntityAIArrowAttack(1.25, 20, 10) for the snow golem: close in on a hostile mob until it has been in sight for a second and is within 10 blocks, then throw a snowball each second. */
static void mob_golem_combat(Mob *m, f32 t)
{
	int target = mob_golem_target(m);
	m->ranged_hold = 0;
	m->has_target = target >= 0;
	if (target < 0) {
		m->see_time = 0.0f;
		m->shoot_timer = -1.0f;
		return;
	}
	{
		const Mob *o = &mobs[target];
		f32 oh = mob_box_height(o), sy = m->y + 1.6f;
		f32 dx = o->x - m->x, dz = o->z - m->z, dist = sqrtf(dx * dx + dz * dz);
		int sees = mob_line_clear(m->x, m->y + 1.7f, m->z, o->x, o->y + oh * 0.85f, o->z);
		f32 diff = wrap_angle(atan2f(dx, dz) - m->yaw);
		m->see_time = sees ? m->see_time + t : 0.0f;
		if (dist <= 10.0f && m->see_time >= 20.0f) {
			m->ranged_hold = 1;
			m->yaw = wrap_angle(m->yaw + clamp_f(diff, -MOB_TURN_RATE * t, MOB_TURN_RATE * t));
			m->path_len = 0;
		} else if (m->state != MOB_FLEE) {
			int gx = floor_to_int(o->x), gy = floor_to_int(o->y), gz = floor_to_int(o->z);
			m->rvec[0] -= t;
			if ((m->goal[0] != gx || m->goal[1] != gy || m->goal[2] != gz) && m->rvec[0] <= 0.0f) {
				mob_path_to(m, gx, gy, gz);
				m->rvec[0] = 20.0f;
			}
			m->state = MOB_WANDER;
		}
		if (m->shoot_timer < 0.0f) m->shoot_timer = 20.0f;
		m->shoot_timer -= t;
		if (m->shoot_timer <= 0.0f && dist <= 10.0f && sees) {
			f32 dy = o->y + oh * 0.85f - 1.1f - sy, f1 = dist * 0.2f;
			projectile_throw((int)(m - mobs), m->x, sy, m->z, dx, dy + f1, dz, 1.6f, 12.0f);
			sound_play_bow_at(1.0f / (mob_rand() * 0.4f + 0.8f), m->x, m->y, m->z);
			m->shoot_timer = 20.0f;
		}
	}
}

/* The iron golem hunts hostile mobs within 16 blocks that it can see, closes in at AI speed 1.0 and clubs the nearest one every second: 7 to 21 damage and a toss upward, EntityIronGolem.attackEntityAsMob. The arms swing for ten ticks. */
static void mob_iron_golem_combat(Mob *m, f32 t)
{
	int target = mob_golem_target(m);
	const Village *v = m->tame ? NULL : village_near(m->x, m->y, m->z, 32);
	f32 pdx = player_x - m->x, pdy = player_y - PLAYER_EYE_HEIGHT - m->y, pdz = player_z - m->z, pd2 = pdx * pdx + pdy * pdy + pdz * pdz;
	m->has_target = 0;
	if (m->attack_cd > 0.0f) m->attack_cd -= t;
	if (m->anger > 0.0f) m->anger -= t;
	/* EntityAIDefendVillage and EntityAIHurtByTarget come before the monsters about */
	if (!m->tame && survival_active && !spectator_mode && world_settings.difficulty != DIFFICULTY_PEACEFUL && pd2 < 256.0f && (m->anger > 0.0f || (v && v->reputation <= -15))) {
		m->has_target = 1;
		m->state = MOB_WANDER;
		m->rvec[0] -= t;
		if (pd2 > 2.8f * 2.8f + 1.2f && m->rvec[0] <= 0.0f) {
			mob_path_to(m, floor_to_int(player_x), floor_to_int(player_y - PLAYER_EYE_HEIGHT), floor_to_int(player_z));
			m->rvec[0] = 20.0f;
		}
		if (pd2 <= 2.8f * 2.8f + 1.2f && m->attack_cd <= 0.0f) {
			m->attack_cd = MOB_ATTACK_TICKS;
			m->yaw = atan2f(pdx, pdz);
			mob_hit_player(m, 7.0f + floorf(mob_rand() * 15.0f));
			player_push(0.0f, 0.4f, 0.0f);
			mob_say(m, SOUND_MOB_ATTACK);
		}
		return;
	}
	if (target < 0) {
		/* EntityAILookAtVillager: by day, one tick in 8000, it stands and holds out a poppy to a villager within six blocks */
		if (m->rose_time > 0.0f) {
			m->rose_time -= t;
			m->state = MOB_IDLE;
			mob_halt(m);
		} else if (sky_dim < 4 && mob_rand() * 8000.0f < t) {
			int i;
			for (i = 0; i < MOB_MAX; ++i) {
				const Mob *o = &mobs[i];
				if (!o->active || o->dying || o->kind != MOB_VILLAGER || fabsf(o->x - m->x) > 7.0f || fabsf(o->y - m->y) > 3.0f || fabsf(o->z - m->z) > 7.0f) continue;
				m->rose_time = 400.0f;
				m->yaw = m->body_yaw = atan2f(o->x - m->x, o->z - m->z);
				break;
			}
		}
		return;
	}
	m->rose_time = 0.0f;
	{
		Mob *o = &mobs[target];
		f32 dx = o->x - m->x, dy = o->y - m->y, dz = o->z - m->z, d2 = dx * dx + dy * dy + dz * dz;
		f32 reach = 2.8f * 2.8f + mob_half_width(o) * 2.0f;
		int gx = floor_to_int(o->x), gy = floor_to_int(o->y), gz = floor_to_int(o->z);
		if (!mob_line_clear(m->x, m->y + 2.5f, m->z, o->x, o->y + mob_box_height(o) * 0.85f, o->z)) return;
		m->has_target = 1;
		m->rvec[0] -= t;
		if (d2 > reach && (m->goal[0] != gx || m->goal[1] != gy || m->goal[2] != gz) && m->rvec[0] <= 0.0f) {
			mob_path_to(m, gx, gy, gz);
			m->rvec[0] = 20.0f;
		}
		m->state = MOB_WANDER;
		if (d2 <= reach && m->attack_cd <= 0.0f) {
			m->attack_cd = MOB_ATTACK_TICKS;
			m->yaw = atan2f(dx, dz);
			mob_hurt_from(o, 7.0f + floorf(mob_rand() * 15.0f), m->x, m->z, 1, 0);
			mob_say(m, SOUND_MOB_ATTACK);
		}
	}
}

/* Villagers run from zombies and pigmen within eight blocks, AIAvoidEntity at speed 0.6. */
static int mob_villager_avoid(Mob *m)
{
	f32 best = MOB_VILLAGER_AVOID_RANGE * MOB_VILLAGER_AVOID_RANGE;
	const Mob *near = NULL;
	int i;
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *o = &mobs[i];
		f32 dx = o->x - m->x, dy = o->y - m->y, dz = o->z - m->z, d2 = dx * dx + dy * dy + dz * dz;
		if (!o->active || (o->kind != MOB_ZOMBIE && o->kind != MOB_PIGZOMBIE) || d2 >= best) continue;
		best = d2;
		near = o;
	}
	if (!near) {
		if (m->state == MOB_FLEE) {
			m->state = MOB_IDLE;
			m->path_len = 0;
			m->timer = 20.0f;
		}
		return 0;
	}
	m->state = MOB_FLEE;
	m->timer = 40.0f;
	if (m->path_index >= m->path_len) mob_flee(m, near->x, near->z);
	return 1;
}

#define VILLAGER_MATE_TICKS 300.0f

/* EntityAIMoveIndoors, EntityAIMoveTowardsRestriction and the walk up to a mate. Returns 1 when one of them owns the path. */
static int mob_villager_think(Mob *m)
{
	Village *v;
	if (m->follow == MOB_GOAL_MATE) {
		Mob *mate = m->prey ? &mobs[m->prey - 1] : NULL;
		f32 dx, dz;
		if (mate && mate->active && !mate->dying && mate->kind == MOB_VILLAGER && m->mate_time > 0.0f) {
			dx = mate->x - m->x;
			dz = mate->z - m->z;
			if (dx * dx + dz * dz > 2.25f) mob_path_near(m, mate->x, mate->y, mate->z);
			else mob_halt(m);
			m->state = MOB_WANDER;
			return 1;
		}
		m->follow = 0;
		m->prey = 0;
		mob_halt(m);
	}
	if (m->follow == MOB_GOAL_HOME) {
		if (m->path_index < m->path_len) return 1;
		m->follow = 0;
	}
	if (!mob_village_day() && mob_under_sky(m) && mob_rand_int(10) == 0) {
		v = village_near(m->x, m->y, m->z, 14);
		if (v) {
			VillageDoor *door = village_door_for(v, floor_to_int(m->x), floor_to_int(m->y), floor_to_int(m->z));
			if (door) {
				++door->crowd;
				m->follow = MOB_GOAL_HOME;
				m->state = MOB_WANDER;
				mob_path_to(m, door->x + door->ix, door->y, door->z + door->iz);
				return 1;
			}
		}
	}
	if (mob_outside_home(m, m->x, m->z) && mob_rand_int(8) == 0) {
		v = village_near(m->x, m->y, m->z, 32);
		if (v) {
			int gx = v->x + mob_rand_int(9) - 4, gz = v->z + mob_rand_int(9) - 4, gy;
			if (mob_ground(gx, floor_to_int(m->y), gz, &gy)) {
				m->follow = MOB_GOAL_HOME;
				m->state = MOB_WANDER;
				mob_path_to(m, gx, gy, gz);
				return 1;
			}
		}
	}
	return 0;
}

/* The child of two villagers: a baby of a profession of its own, and both parents rest five minutes. */
static void mob_villager_birth(Mob *m, Mob *mate)
{
	Mob *child;
	m->grow_age = mate->grow_age = 6000.0f;
	child = mob_spawn(MOB_VILLAGER, mate->x, mate->y, mate->z);
	if (!child) return;
	child->grow_age = -24000.0f;
	child->variant = (u8)mob_rand_int(5);
	mob_villager_shows(child, VILLAGER_LOVES);
}

/* What a villager does every tick: make itself known to its village, open and shut doors, and court. */
static void mob_villager_tick(Mob *m, f32 ticks)
{
	int x = floor_to_int(m->x), y = floor_to_int(m->y + 0.1f), z = floor_to_int(m->z), i;
	if (mob_rand() * 95.0f < ticks) village_villager_at(x, y, z);
	/* EntityAIOpenDoor: the door ahead on the way swings open, and shuts a second after it is left behind */
	if (m->path_index < m->path_len) {
		const int *next = m->path[m->path_index];
		if (block_at(next[0], next[1], next[2]) == BLOCK_OAK_DOOR && fabsf(next[0] + 0.5f - m->x) < 1.5f && fabsf(next[2] + 0.5f - m->z) < 1.5f) {
			device_set_open(next[0], next[1], next[2], 1);
			m->perch_at[0] = next[0];
			m->perch_at[1] = next[1];
			m->perch_at[2] = next[2];
			m->perch_time = 20.0f;
		}
	}
	if (m->perch_time > 0.0f && (x != m->perch_at[0] || z != m->perch_at[2])) {
		m->perch_time -= ticks;
		if (m->perch_time <= 0.0f && block_at(m->perch_at[0], m->perch_at[1], m->perch_at[2]) == BLOCK_OAK_DOOR) device_set_open(m->perch_at[0], m->perch_at[1], m->perch_at[2], 0);
	}
	if (m->follow == MOB_GOAL_MATE) {
		Mob *mate = m->prey ? &mobs[m->prey - 1] : NULL;
		if (!mate || !mate->active || mate->dying || mate->kind != MOB_VILLAGER) return;
		if (mob_rand() * 35.0f < ticks) mob_villager_shows(m, VILLAGER_LOVES);
		m->mate_time -= ticks;
		if (m->mate_time <= 0.0f) {
			f32 dx = mate->x - m->x, dz = mate->z - m->z;
			if (dx * dx + dz * dz <= 2.25f && mate->grow_age == 0.0f) mob_villager_birth(m, mate);
			m->follow = 0;
			m->prey = 0;
		}
		return;
	}
	/* EntityAIVillagerMate: tried one time in five hundred every third tick */
	if (m->grow_age != 0.0f || m->state == MOB_FLEE || mob_rand() * 1500.0f >= ticks) return;
	{
		Village *v = village_near(m->x, m->y, m->z, 0);
		if (!v || !village_mating_allowed(v)) return;
		for (i = 0; i < MOB_MAX; ++i) {
			const Mob *o = &mobs[i];
			if (o == m || !o->active || o->dying || o->kind != MOB_VILLAGER || o->grow_age != 0.0f || fabsf(o->x - m->x) > 8.0f || fabsf(o->y - m->y) > 3.0f || fabsf(o->z - m->z) > 8.0f) continue;
			m->follow = MOB_GOAL_MATE;
			m->prey = (u8)(i + 1);
			m->mate_time = VILLAGER_MATE_TICKS;
			m->think = 0.0f;
			return;
		}
	}
}

/* Snow golems melt in warm biomes and leave a snow layer behind them where it is cold. */
static void mob_golem_environment(Mob *m, f32 t)
{
	int x = floor_to_int(m->x), y = floor_to_int(m->y), z = floor_to_int(m->z);
	WorldChunk *chunk = find_chunk(chunk_coordinate(x), chunk_coordinate(z));
	f32 temperature = 0.5f;
	if (chunk) temperature = biome_def(chunk->biome[x - chunk->chunk_x * CHUNK_SIZE][z - chunk->chunk_z * CHUNK_SIZE])->temperature;
	(void)t;
	if (temperature > 1.0f) {
		mob_hurt(m, 1.0f); /* each tick, so as often as the protection after a hit lets it */
		if (m->dying) return;
	}
	/* EntitySnowman.onLivingUpdate: a layer under each of the four corners a quarter block out */
	if (temperature < 0.8f) {
		int i;
		for (i = 0; i < 4; ++i) {
			x = floor_to_int(m->x + (f32)(i % 2 * 2 - 1) * 0.25f);
			z = floor_to_int(m->z + (f32)(i / 2 % 2 * 2 - 1) * 0.25f);
			if (block_at(x, y, z) == BLOCK_AIR && solid_at(x, y - 1, z) && block_at(x, y - 1, z) != BLOCK_SNOW_LAYER) set_block(x, y, z, BLOCK_SNOW_LAYER);
		}
	}
}

/* The bits of snow an iron golem and the wither are put together in, their head at x, y, z. */
void mobs_build_puffs(int x, int y, int z)
{
	int i;
	for (i = 0; i < 120; ++i) spawn_item_crack(ITEM_SNOWBALL, (f32)x + mob_rand(), (f32)(y - 2) + mob_rand() * 3.9f, (f32)z + mob_rand(), 0.0f, 0.0f, 0.0f);
}

int mobs_try_build_golem(int x, int y, int z)
{
	int dx;
	if (block_at(x, y, z) != BLOCK_PUMPKIN) return 0;
	if (block_at(x, y - 1, z) == BLOCK_SNOW && block_at(x, y - 2, z) == BLOCK_SNOW) {
		set_block(x, y, z, BLOCK_AIR);
		set_block(x, y - 1, z, BLOCK_AIR);
		set_block(x, y - 2, z, BLOCK_AIR);
		mob_spawn(MOB_SNOW_GOLEM, x + 0.5f, (f32)(y - 2), z + 0.5f);
		for (dx = 0; dx < 120; ++dx) spawn_snow_puff((f32)x + mob_rand(), (f32)(y - 2) + mob_rand() * 2.5f, (f32)z + mob_rand());
		return 1;
	}
	/* Iron golem: three iron blocks upright with one more either side of the middle, under the pumpkin. */
	if (block_at(x, y - 1, z) != BLOCK_IRON_BLOCK || block_at(x, y - 2, z) != BLOCK_IRON_BLOCK || block_at(x, y - 3, z) != BLOCK_IRON_BLOCK) return 0;
	for (dx = 0; dx < 2; ++dx) {
		int ax = dx ? 0 : 1, az = dx ? 1 : 0;
		if (block_at(x + ax, y - 2, z + az) == BLOCK_IRON_BLOCK && block_at(x - ax, y - 2, z - az) == BLOCK_IRON_BLOCK) {
			set_block(x, y, z, BLOCK_AIR);
			set_block(x, y - 1, z, BLOCK_AIR);
			set_block(x, y - 2, z, BLOCK_AIR);
			set_block(x, y - 3, z, BLOCK_AIR);
			set_block(x + ax, y - 2, z + az, BLOCK_AIR);
			set_block(x - ax, y - 2, z - az, BLOCK_AIR);
			{
				Mob *golem = mob_spawn(MOB_IRON_GOLEM, x + 0.5f, (f32)(y - 3), z + 0.5f);
				if (golem) golem->tame = 1; /* built by the player: it never turns on them */
			}
			mobs_build_puffs(x, y, z);
			return 1;
		}
	}
	return 0;
}

/* EntityAILeapAtTarget: from two to four blocks off, now and then. */
static void mob_leap(Mob *m, f32 tx, f32 tz, f32 dist_sq, f32 ticks)
{
	f32 dx = tx - m->x, dz = tz - m->z, len = sqrtf(dx * dx + dz * dz);
	int spider = m->kind == MOB_SPIDER || m->kind == MOB_CAVE_SPIDER; /* EntitySpider pounces from two to six blocks, one tick in ten */
	if (!m->on_ground || dist_sq < 4.0f || dist_sq > (spider ? 36.0f : 16.0f) || len < 0.01f || mob_rand() * (spider ? 10.0f : 15.0f) >= ticks) return;
	m->kvx += dx / len * 0.4f;
	m->kvz += dz / len * 0.4f;
	m->vy = 0.4f;
}

/* A wolf or cat at its prey. */
static void mob_pet_fight(Mob *m, f32 ticks)
{
	Mob *o = mob_prey_of(m);
	f32 dx, dy, dz, d2, reach;
	if (!o || m->sitting) return;
	dx = o->x - m->x;
	dy = o->y - m->y;
	dz = o->z - m->z;
	d2 = dx * dx + dz * dz;
	reach = 1.2f + mob_half_width(o);
	if (m->kind != MOB_ZOMBIE) mob_leap(m, o->x, o->z, d2, ticks);
	if (d2 <= reach * reach && fabsf(dy) < 2.0f && m->attack_cd <= 0.0f) {
		f32 damage = m->kind == MOB_OCELOT ? 3.0f : (m->tame ? 4.0f : 2.0f);
		if (o->kind == MOB_WOLF) damage = (damage + 1.0f) * 0.5f; /* a wolf shrugs off half of what is not a player */
		if (m->tame) { o->by_player = 1; o->credit = 100.0f; } /* a pet's kill drops experience */
		if (m->kind == MOB_ZOMBIE || m->kind == MOB_PIGZOMBIE) damage = mob_defs[m->kind].attack + (m->wield ? (f32)item_def(m->wield)->attack : 0.0f);
		mob_hurt_from(o, damage, m->x, m->z, 1, 0);
		m->attack_cd = MOB_ATTACK_TICKS;
		/* EntityZombie.onKillEntity: a villager it kills rises as one of them, always on hard and half the time on normal */
		if (m->kind == MOB_ZOMBIE && o->kind == MOB_VILLAGER && o->dying && (world_settings.difficulty == DIFFICULTY_HARD || (world_settings.difficulty == DIFFICULTY_NORMAL && mob_rand_int(2)))) {
			f32 ox = o->x, oy = o->y, oz = o->z, grow = o->grow_age;
			Mob *risen;
			o->active = 0;
			risen = mob_spawn(MOB_ZOMBIE, ox, oy, oz);
			if (risen) {
				risen->variant = 1;
				risen->grow_age = grow < 0.0f ? MOB_BABY_FOREVER : 0.0f;
				mob_say(risen, SOUND_MOB_SPECIAL_BIG); /* mob.zombie.infect */
			}
			m->prey = 0;
		}
	}
}

/* EntityAICreeperSwell and EntityCreeper.onUpdate: within three blocks of its target the creeper stops and swells. It keeps on until the target is seven blocks off or out of sight, then the fuse burns back down. Touching does nothing: only the fuse sets it off. */
static void mob_creeper_fuse(Mob *m, f32 ticks, f32 dist_sq, int hostile_on)
{
	int target = m->state == MOB_CHASE && (hostile_on || m->anger > 0.0f), burning;
	if (m->swell > 0 || (target && dist_sq < MOB_FUSE_START * MOB_FUSE_START))
		m->swell = target && dist_sq <= MOB_FUSE_ABORT * MOB_FUSE_ABORT && mob_line_clear(m->x, m->y + 1.45f, m->z, player_x, player_y, player_z) ? 1 : -1;
	burning = m->swell > 0 || m->ignited;
	if (burning && m->fuse <= 0.0f) sound_play_primed_at(m->x, m->y, m->z);
	m->fuse += burning ? ticks : -ticks;
	if (m->fuse < 0.0f) m->fuse = 0.0f;
	if (m->fuse >= MOB_FUSE_TICKS) mob_explode(m);
}

/* Melee for zombies and spiders, arrows for skeletons, the fuse for creepers. */
static void mob_combat(Mob *m, const MobDef *d, f32 ticks, f32 dist_sq, int hostile_on)
{
	if (m->kind == MOB_CREEPER) {
		mob_creeper_fuse(m, ticks, dist_sq, hostile_on);
		return;
	}
	if (m->kind == MOB_SNOW_GOLEM) {
		mob_golem_combat(m, ticks);
		return;
	}
	if (m->kind == MOB_IRON_GOLEM) {
		mob_iron_golem_combat(m, ticks);
		return;
	}
	if (m->kind == MOB_VILLAGER) return; /* its prey is the mate it walks up to */
	if (m->prey) {
		mob_pet_fight(m, ticks);
		return;
	}
	if (m->anger > 0.0f) m->anger -= ticks;
	if (!(d->hostile && hostile_on) && m->anger <= 0.0f) return;
	if (m->state == MOB_CHASE && mob_bright_spider(m) && mob_rand() * 100.0f < ticks) {
		/* EntitySpider.attackEntity: in the light it loses interest, one tick in a hundred */
		m->state = MOB_IDLE;
		m->timer = mob_idle_ticks();
		mob_halt(m);
		return;
	}
	if ((m->kind == MOB_WOLF || m->kind == MOB_SPIDER || m->kind == MOB_CAVE_SPIDER) && m->state == MOB_CHASE) mob_leap(m, player_x, player_z, dist_sq, ticks);
	if (m->kind == MOB_BLAZE) {
		mob_blaze_attack(m, ticks, player_x, player_y, player_z, dist_sq);
		return;
	}
	if (m->kind == MOB_SKELETON && m->variant != 1) {
		mob_ranged(m, ticks, dist_sq);
		return;
	}
	if (m->kind == MOB_WITCH) {
		mob_witch_throw(m, ticks, dist_sq);
		return;
	}
	if (m->kind == MOB_SKELETON && m->variant == 1) {
		/* The wither skeleton: four damage of its own and the stone sword's. */
		if (m->state == MOB_CHASE && m->attack_cd <= 0.0f && dist_sq <= 2.4f * 2.4f) {
			mob_hit_player(m, 4.0f + (m->wield ? (f32)item_def(m->wield)->attack : 0.0f));
			m->attack_cd = MOB_ATTACK_TICKS;
		}
		return;
	}
	if (m->state == MOB_CHASE && m->attack_cd <= 0.0f && dist_sq <= d->reach * d->reach) {
		mob_hit_player(m, d->attack + (m->wield && (m->kind == MOB_ZOMBIE || m->kind == MOB_PIGZOMBIE) ? (f32)item_def(m->wield)->attack : 0.0f));
		m->attack_cd = MOB_ATTACK_TICKS;
	}
}

/* EntityWitch: AIArrowAttack with a 60 tick interval and 10 block range. It stands still once it has seen its target for a second, then throws a harming potion aimed a fifth of the flight distance high. */
static void mob_witch_throw(Mob *m, f32 ticks, f32 dist_sq)
{
	const f32 range = 10.0f;
	int sees = mob_line_clear(m->x, m->y + SKELETON_EYE_HEIGHT, m->z, player_x, player_y, player_z);
	if (m->state != MOB_CHASE || m->drink) {
		m->see_time = 0.0f;
		m->shoot_timer = -1.0f;
		m->ranged_hold = 0;
		return;
	}
	m->see_time = sees ? m->see_time + ticks : 0.0f;
	m->ranged_hold = dist_sq <= range * range && m->see_time >= 20.0f;
	if (m->shoot_timer < 0.0f) {
		m->shoot_timer = 60.0f;
		return;
	}
	m->shoot_timer -= ticks;
	if (m->shoot_timer > 0.0f) return;
	if (dist_sq > range * range || !sees) {
		m->shoot_timer = -1.0f;
		return;
	}
	{
		f32 sy = m->y + 1.52f, dx = player_x - m->x, dz = player_z - m->z, dy = player_y - 1.1f - sy, flat = sqrtf(dx * dx + dz * dz);
		/* EntityWitch.attackEntityWithRangedAttack: slow a far target, poison a healthy one, sometimes weaken a near one, else harm */
		int potion = POT_HARM;
		if (flat >= 8.0f && effect_amp(FX_SLOWNESS) < 0) potion = POT_SLOW;
		else if (health >= 8.0f && effect_amp(FX_POISON) < 0) potion = POT_POISON;
		else if (flat <= 3.0f && effect_amp(FX_WEAKNESS) < 0 && mob_rand() < 0.25f) potion = POT_WEAK;
		projectile_potion((int)(m - mobs), potion, m->x, sy, m->z, dx, dy + flat * 0.2f, dz);
		mob_say(m, SOUND_MOB_ATTACK);
	}
	m->shoot_timer = 60.0f;
}

static void mob_look(Mob *m, const MobDef *d, f32 ticks, f32 py, f32 dx, f32 dz, f32 dist_sq);

#include "boss.inc"

static void crystal_tick(Mob *m, f32 ticks);

/* What has no AI: the giant stands (it has no tasks in 1.7.10) and a crystal hangs where it was put. */
static void mob_static_tick(Mob *m, const MobDef *d, f32 ticks, f32 py, f32 dx, f32 dz, f32 dist_sq)
{
	if (m->kind == MOB_ENDER_CRYSTAL) return;
	if (m->kind == MOB_GIANT) mob_fall(m, ticks);
	if (m->attack_cd > 0.0f) m->attack_cd -= ticks;
	if (m->kvx != 0.0f || m->kvz != 0.0f) {
		f32 keep = powf(m->on_ground ? 0.546f : 0.91f, ticks);
		if (m->kind == MOB_GIANT) mob_step(m, m->kvx * ticks, m->kvz * ticks);
		m->kvx *= keep;
		m->kvz *= keep;
		if (fabsf(m->kvx) + fabsf(m->kvz) < 0.005f) m->kvx = m->kvz = 0.0f;
	}
	mob_look(m, d, ticks, py, dx, dz, dist_sq);
}

/* EntityBodyHelper. A walking mob's body takes its heading at once (the heading itself turns 30 degrees a tick) and the head is held within 75 degrees of it. A standing mob's body lets the head swing 75 degrees, and once the head has stayed within 15 degrees of one spot for ten ticks the allowance shrinks to nothing over ten more, so the body turns round to face where the head looks. head_yaw is body minus head, so a body turn adds to it and the head keeps its world direction. */
static void mob_body(Mob *m, f32 ticks)
{
	f32 head = m->body_yaw - m->head_yaw, bound = MOB_HEAD_LIMIT, rel;
	const int steered = mob_steered;
	mob_steered = 0;
	if (steered || m->move_speed > MOB_BODY_MOVE_SPEED || m->path_index < m->path_len) { /* a mob turning on the spot before it walks counts as under way */
		m->body_yaw = m->yaw;
		m->head_yaw = clamp_f(wrap_angle(m->body_yaw - head), -MOB_HEAD_LIMIT, MOB_HEAD_LIMIT);
		m->head_ref = m->body_yaw - m->head_yaw;
		m->body_count = 0.0f;
		return;
	}
	if (fabsf(wrap_angle(head - m->head_ref)) > MOB_HEAD_STILL) {
		m->body_count = 0.0f;
		m->head_ref = head;
	} else {
		m->body_count += ticks;
		if (m->body_count > 10.0f) bound = fmaxf(1.0f - (m->body_count - 10.0f) / 10.0f, 0.0f) * MOB_HEAD_LIMIT;
	}
	rel = clamp_f(wrap_angle(m->body_yaw - head), -bound, bound);
	m->body_yaw = wrap_angle(head + rel);
	m->head_yaw = rel;
	m->yaw = m->body_yaw; /* it will set off from how it stands. Left where it was, the body flipped back to it at the first step and came round again */
}

/* EntityLookHelper. The head turns up to 10 degrees a tick toward what it looks at, or back to the body when it looks at nothing, and the pitch is not kept: it is redrawn each tick, at most 40 degrees up or down. Hostiles look at the player while chasing; standing mobs watch a close player (EntityAIWatchClosest) or glance at a random direction all the way round (EntityAILookIdle). */
static void mob_look(Mob *m, const MobDef *d, f32 ticks, f32 py, f32 dx, f32 dz, f32 dist_sq)
{
	f32 range = d->hostile ? MOB_WATCH_HOSTILE : MOB_WATCH_PASSIVE;
	f32 target_yaw = 0.0f, target_pitch = 0.0f;
	int watch;
	if (m->look_timer > 0.0f) m->look_timer -= ticks;
	watch = m->state == MOB_CHASE || (m->state == MOB_IDLE && m->on_ground && !m->moving && m->look_timer > 0.0f && m->look_player);
	if (!watch && m->look_timer <= 0.0f) {
		if (m->state == MOB_IDLE && m->on_ground && !m->moving && dist_sq < range * range && mob_rand() < MOB_WATCH_CHANCE * ticks) {
			m->look_timer = MOB_WATCH_TICKS + mob_rand() * MOB_WATCH_TICKS;
			m->look_player = 1;
			watch = 1;
		} else if (m->state == MOB_IDLE && !m->moving && mob_rand() < MOB_LOOK_CHANCE * ticks) {
			m->look_timer = MOB_LOOK_TICKS + mob_rand() * MOB_LOOK_TICKS;
			m->look_player = 0;
			m->look_yaw = mob_rand() * 2.0f * MOB_PI; /* a world direction */
			m->look_pitch = 0.0f;
		}
	}
	if (watch) {
		f32 horiz = sqrtf(dx * dx + dz * dz);
		f32 head_h = mobs_head_height(m->kind);
		target_yaw = wrap_angle(m->body_yaw - atan2f(dx, dz));
		target_pitch = atan2f(m->y + (head_h > 0.0f ? head_h : d->height * 0.9f) - (py + PLAYER_HEIGHT * 0.5f), horiz);
	} else if (m->look_timer > 0.0f && !m->look_player) {
		target_yaw = wrap_angle(m->body_yaw - m->look_yaw);
		target_pitch = m->look_pitch;
	}
	m->head_yaw = wrap_angle(m->head_yaw + clamp_f(wrap_angle(target_yaw - m->head_yaw), -MOB_HEAD_YAW_RATE * ticks, MOB_HEAD_YAW_RATE * ticks));
	m->head_pitch = (watch || (m->look_timer > 0.0f && !m->look_player)) ? clamp_f(target_pitch, -MOB_HEAD_PITCH_LIMIT, MOB_HEAD_PITCH_LIMIT) : 0.0f;
	mob_body(m, ticks);
}

/* EntityLiving.canDespawn: animals, villagers and golems stay; everything else may go. */
static int mob_can_despawn(const Mob *m)
{
	if (m->gear_found || m->cure_time > 0.0f) return 0;
	switch (m->kind) {
	/* a wild wolf or ocelot goes after two minutes, as canDespawn has it */
	case MOB_WOLF: case MOB_OCELOT:
		return !m->tame && m->age > 2400.0f;
	case MOB_PIG: case MOB_COW: case MOB_SHEEP: case MOB_CHICKEN: case MOB_MUSHROOM_COW: case MOB_HORSE:
	case MOB_VILLAGER: case MOB_IRON_GOLEM: case MOB_SNOW_GOLEM: case MOB_WITHER: case MOB_ENDER_DRAGON: case MOB_ENDER_CRYSTAL: case MOB_GIANT:
		return 0;
	default:
		return 1;
	}
}

static f32 ride_forward, ride_strafe, ride_ticks, ride_charge;
static int ride_jump, ride_jump_held, ride_count;

static void ride_reset(void)
{
	ride_speed = 0.0f;
	boosting = 0;
	ride_charge = 0.0f;
	ride_count = 0;
	ride_jump = ride_jump_held = 0;
}

/* Animals, villagers and golems stay in the world (and in the save) however far the player goes, as in 1.7.10; a saddled pig always does. */
static MobRecord stash[MOB_STASH_MAX];
static int stash_count;
static f32 stash_timer;

#define STASH_RESTORE_RANGE 48.0f /* blocks: inside this a stashed mob comes back */
#define STASH_COUNT_RANGE 96.0f /* blocks: stashed animals this near still count toward the spawn cap */

static int mob_persists(const Mob *m)
{
	if (m->kind == MOB_ENDER_DRAGON) return 1; /* dying too: what it leaves behind is the only way home */
	return !m->dying && (m->saddled || m->tame || m->name || m->leash || !mob_can_despawn(m));
}

static void record_mob(const Mob *m, MobRecord *r)
{
	r->x = m->x; r->y = m->y; r->z = m->z; r->yaw = m->yaw; r->health = m->health; r->grow_age = m->grow_age;
	r->kind = m->kind; r->variant = m->variant; r->marking = m->marking; r->color = m->color;
	r->sheared = m->sheared; r->saddled = m->saddled; r->size = m->size; r->leash = m->leash;
	r->tame = m->tame; r->sitting = m->sitting; r->collar = m->collar; r->horse_armour = m->horse_armour; r->temper = m->temper;
	r->horse_type = m->horse_type; r->pack = m->pack; r->name = m->name;
	r->post[0] = m->post[0]; r->post[1] = m->post[1]; r->post[2] = m->post[2];
	r->max_health = m->max_health; r->run_speed = m->run_speed; r->jump_strength = m->jump_strength;
	memcpy(r->gear, m->gear, sizeof r->gear);
	r->gear_found = m->gear_found; r->loots = m->loots; r->wield = m->wield; r->cure_time = m->cure_time;
	memcpy(r->found, m->found, sizeof r->found);
}

static void stash_record(const MobRecord *r)
{
	int i;
	if (stash_count < MOB_STASH_MAX) {
		stash[stash_count++] = *r;
		return;
	}
	/* full: the oldest one that is neither saddled nor tamed makes way */
	for (i = 0; i < MOB_STASH_MAX - 1 && (stash[i].saddled || stash[i].tame || stash[i].name || stash[i].leash || stash[i].kind >= MOB_WITHER); ++i) {}
	memmove(&stash[i], &stash[i + 1], (size_t)(MOB_STASH_MAX - 1 - i) * sizeof stash[0]);
	stash[MOB_STASH_MAX - 1] = *r;
}

static void dragons_let_go(const Mob *crystal);

static void stash_mob(Mob *m)
{
	MobRecord r;
	record_mob(m, &r);
	stash_record(&r);
	if (m->kind == MOB_ENDER_CRYSTAL) dragons_let_go(m); /* out of reach, not blown up: no dragon is hurt by it */
	m->active = 0;
}

int mobs_riding(void) { return ridden_mob >= 0; }
void mobs_leave(void) { ridden_mob = -1; }
int mobs_ridden(int index) { return ridden_mob == index; }

void mobs_ride_input(f32 forward, f32 strafe, int jump)
{
	ride_forward = forward;
	ride_strafe = strafe;
	ride_jump = jump;
}

const Mob *mobs_ridden_horse(void)
{
	return ridden_mob >= 0 && mobs[ridden_mob].kind == MOB_HORSE ? &mobs[ridden_mob] : NULL;
}

f32 mobs_jump_charge(void)
{
	return ride_charge;
}

int mobs_open_mount(void)
{
	const Mob *m = mobs_ridden_horse();
	if (!m || !m->tame) return 0;
	container_open_horse(ridden_mob);
	return 1;
}

static void mob_mount(int index)
{
	if (ridden_mob >= 0 || boats_riding()) return;
	ridden_mob = index;
	ride_reset();
	player_flying = 0;
	if (mobs[index].kind == MOB_HORSE) yaw = mobs[index].yaw;
}

/* EntityPlayerSP: holding jump fills the bar, fast to the top and then sagging; letting go jumps with it. */
static void horse_jump_tick(Mob *m)
{
	if (ride_count < 0 && ++ride_count == 0) ride_charge = 0.0f;
	if (ride_jump_held && !ride_jump) {
		int power = (int)(ride_charge * 100.0f);
		ride_count = -10;
		if (m->on_ground) {
			/* EntityHorse.setJumpPower and moveEntityWithHeading */
			f32 w = power >= 90 ? 1.0f : 0.4f + 0.4f * (f32)power / 90.0f;
			m->vy = m->jump_strength * w;
			m->on_ground = 0;
			if (ride_forward > 0.0f) {
				m->vx += 0.4f * sinf(m->yaw) * w;
				m->vz += 0.4f * cosf(m->yaw) * w;
			}
			m->rear_time = 20.0f;
			mob_say(m, SOUND_MOB_HURT_BIG); /* mob.horse.jump */
		}
	} else if (!ride_jump_held && ride_jump) {
		ride_count = 0;
		ride_charge = 0.0f;
	} else if (ride_jump_held) {
		++ride_count;
		ride_charge = ride_count < 10 ? (f32)ride_count * 0.1f : 0.8f + 2.0f / (f32)(ride_count - 9) * 0.1f;
	}
	ride_jump_held = ride_jump;
}

/* EntityHorse.moveEntityWithHeading with a rider on a saddle: it goes where they look, sideways at half and back at a quarter. */
static void mob_ride_horse(Mob *m, f32 ticks)
{
	f32 forward = ride_forward, strafe = ride_strafe * 0.5f, len, s, c;
	if (forward <= 0.0f) forward *= 0.25f;
	m->yaw = m->body_yaw = yaw;
	s = sinf(m->yaw);
	c = cosf(m->yaw);
	for (ride_ticks += ticks; ride_ticks >= 1.0f; ride_ticks -= 1.0f) horse_jump_tick(m);
	len = sqrtf(forward * forward + strafe * strafe);
	if (len > 1.0f) {
		forward /= len;
		strafe /= len;
	}
	if (m->on_ground || m->in_water) {
		/* the ground speed of a living entity is 2.158 times its speed attribute a tick */
		f32 speed = m->in_water ? 0.1f : 2.158f * m->run_speed;
		m->vx = (s * forward + c * strafe) * speed;
		m->vz = (c * forward - s * strafe) * speed;
	} else {
		/* in the air it keeps its pace and only steers a little */
		f32 keep = powf(0.91f, ticks), accel = m->run_speed * 0.1f * ticks;
		m->vx = m->vx * keep + (s * forward + c * strafe) * accel;
		m->vz = m->vz * keep + (c * forward - s * strafe) * accel;
	}
	mob_step(m, m->vx * ticks, m->vz * ticks);
	m->move_speed = sqrtf(m->vx * m->vx + m->vz * m->vz);
	m->moving = m->move_speed > 0.01f;
}

void mobs_dismount(void)
{
	const Mob *m;
	if (ridden_mob < 0) return;
	m = &mobs[ridden_mob];
	ridden_mob = -1;
	player_dismount_beside(m->x, m->y, m->z, m->y + mob_box_height(m));
}

/* The carrot on a stick wears out into a plain fishing rod. */
static void carrot_wear(int amount)
{
	hand_item_damage(amount);
	if (inventory[hotbar_selection].count) return;
	inventory[hotbar_selection].item = ITEM_FISHING_ROD;
	inventory[hotbar_selection].count = 1;
	inventory[hotbar_selection].wear = 0;
	selected_block = hand_block();
}

void mobs_carrot_boost(void)
{
	if (ridden_mob < 0 || boosting || ride_speed <= PIG_RIDE_SPEED * 0.3f) return;
	if (item_def(ITEM_CARROT_ON_A_STICK)->durability - inventory[hotbar_selection].wear < 7) return;
	boosting = 1;
	boost_time = 0.0f;
	boost_length = (f32)(140 + mob_rand_int(841));
	carrot_wear(7);
}

/* EntityAIControlledByPlayer: with a carrot on a stick held out, the pig turns toward the rider's view and slowly gathers speed. Its own jump takes a one block step. */
static void mob_ride(Mob *m, f32 ticks)
{
	f32 turn = fmodf(yaw - m->yaw, MOB_TWO_PI), most = MOB_TWO_PI / 72.0f, forward, speed;
	if (turn > MOB_TWO_PI * 0.5f) turn -= MOB_TWO_PI;
	if (turn < -MOB_TWO_PI * 0.5f) turn += MOB_TWO_PI;
	turn *= 0.5f;
	m->yaw += (turn > most ? most : turn < -most ? -most : turn) * ticks;
	if (ride_speed < PIG_RIDE_SPEED) ride_speed += (PIG_RIDE_SPEED - ride_speed) * clamp_f(0.01f * ticks, 0.0f, 1.0f);
	forward = ride_speed;
	if (boosting) {
		boost_time += ticks;
		if (boost_time > boost_length) boosting = 0;
		else forward += ride_speed * 1.15f * sinf(boost_time / boost_length * MOB_TWO_PI * 0.5f);
	}
	/* blocks a tick for that forward input: vanilla moves a ridden pig twice a tick */
	speed = forward * (m->in_water ? 0.1f : 0.55f);
	mob_step(m, sinf(m->yaw) * speed * ticks, cosf(m->yaw) * speed * ticks);
	m->moving = 1;
	m->move_speed = speed;
	m->body_yaw = m->yaw;
	if (!boosting && ride_speed >= PIG_RIDE_SPEED * 0.5f && mob_rand() < 0.006f * ticks) carrot_wear(1);
}

static int mob_head_in_block(const Mob *m)
{
	f32 hw = mob_half_width(m) * 0.8f, eye = m->y + mob_box_height(m) * 0.85f;
	int i;
	for (i = 0; i < 8; ++i)
		if (block_suffocates(block_at(floor_to_int(m->x + (i & 1 ? hw : -hw)), floor_to_int(eye + (i & 2 ? 0.05f : -0.05f)), floor_to_int(m->z + (i & 4 ? hw : -hw))))) return 1;
	return 0;
}

static int mob_touches_cactus(const Mob *m)
{
	f32 hw = mob_half_width(m) + 0.02f;
	int x, y, z;
	for (x = floor_to_int(m->x - hw); x <= floor_to_int(m->x + hw); ++x)
		for (y = floor_to_int(m->y - 0.02f); y <= floor_to_int(m->y + mob_box_height(m)); ++y)
			for (z = floor_to_int(m->z - hw); z <= floor_to_int(m->z + hw); ++z)
				if (block_at(x, y, z) == BLOCK_CACTUS) return 1;
	return 0;
}

/* getTalkInterval: ticks after a sound before the next can come */
static f32 mob_talk_interval(int kind)
{
	switch (kind) {
	case MOB_HORSE: return 400.0f;
	case MOB_PIG: case MOB_COW: case MOB_MUSHROOM_COW: case MOB_SHEEP: case MOB_CHICKEN: case MOB_WOLF: case MOB_OCELOT:
	case MOB_SQUID: case MOB_IRON_GOLEM: case MOB_SNOW_GOLEM: return 120.0f;
	default: return 80.0f;
	}
}

/* getLivingSound of the pets; a wild ocelot is silent. */
static void mob_ambient(Mob *m)
{
	if (m->kind == MOB_OCELOT) {
		if (m->tame) mob_say(m, m->love > 0.0f ? SOUND_MOB_SPECIAL /* purr */ : SOUND_MOB_AMBIENT);
	} else if (m->kind == MOB_WOLF) {
		if (m->anger > 0.0f) mob_say(m, SOUND_MOB_ATTACK); /* growl */
		else if (mob_rand() * 3.0f < 1.0f) mob_say(m, m->tame && m->health < 10.0f ? SOUND_MOB_SPECIAL /* whine */ : SOUND_MOB_SPECIAL_BIG /* panting */);
		else mob_say(m, SOUND_MOB_AMBIENT);
	} else if (m->kind == MOB_ENDERMAN) {
		mob_say(m, m->anger > 0.0f ? SOUND_MOB_ATTACK /* scream */ : SOUND_MOB_AMBIENT);
	} else if (m->kind == MOB_VILLAGER) {
		mob_say(m, container_trading_with(m->color | m->marking << 8) ? SOUND_MOB_ATTACK /* haggle */ : SOUND_MOB_AMBIENT);
	} else {
		/* EntityHorse.getLivingSound: one time in ten it rears with it */
		if (m->kind == MOB_HORSE && mob_rand_int(10) == 0 && m->graze_time <= 0.0f && m->rear_time <= 0.0f && !(ridden_mob >= 0 && m == &mobs[ridden_mob])) m->rear_time = 20.0f;
		mob_say(m, SOUND_MOB_AMBIENT);
	}
}

static void mob_tick(Mob *m, f32 ticks, f32 px, f32 py, f32 pz, int hostile_on)
{
	const MobDef *d = &mob_defs[m->kind];
	f32 dx = px - m->x, dy = py - m->y, dz = pz - m->z;
	f32 dist_sq = dx * dx + dy * dy + dz * dz;
	f32 k;
	m->moving = 0;
	m->move_speed = 0.0f;
	m->climbing = 0;
	if (!hostile_on) m->anger = 0.0f; /* creative or peaceful: a blow makes nobody an enemy, and a change of mode calms them */
	if (in_end() && m->kind == MOB_ENDER_DRAGON) {
		dist_sq = 0.0f; /* it flies on wherever the player is */
	} else if (in_end() && m->kind == MOB_ENDER_CRYSTAL) {
		/* the dragon draws on those far from the player as well, so they stay for as long as their chunk does */
		if (chunk_in_play(m->x, m->z)) crystal_tick(m, ticks);
		else stash_mob(m);
		return;
	} else if (mob_persists(m)) {
		if (dist_sq > MOB_DESPAWN_RANGE * MOB_DESPAWN_RANGE || !chunk_in_play(m->x, m->z)) {
			stash_mob(m);
			return;
		}
	} else if (dist_sq > MOB_DESPAWN_RANGE * MOB_DESPAWN_RANGE) {
		m->active = 0;
		return;
	}
	/* EntityLiving.despawnEntity: thirty seconds past 32 blocks, and then one tick in 800. Waiting goes three times as fast for a monster in the light, and
	 * goes on for those too far away to act, which would otherwise keep their place from the ones that could. */
	if (dist_sq < MOB_DESPAWN_NEAR * MOB_DESPAWN_NEAR || (m->hurt_time > 0.0f && dist_sq < MOB_ACTIVE_RANGE * MOB_ACTIVE_RANGE)) m->far_time = 0.0f;
	else if (!m->dying && !mob_persists(m)) {
		m->far_time += mob_is_monster(m->kind) && mob_spawn_light(floor_to_int(m->x), floor_to_int(m->y + 0.5f), floor_to_int(m->z)) >= MOB_SPIDER_LIGHT ? 3.0f * ticks : ticks;
		if (m->far_time > MOB_DESPAWN_AGE && mob_rand() * 800.0f < ticks) {
			m->active = 0;
			return;
		}
	}
	if (dist_sq > MOB_ACTIVE_RANGE * MOB_ACTIVE_RANGE) {
		if (in_end() && m->vy < -0.8f * MOB_FALL_SPEED) m->active = 0; /* off the edge, and nothing to land on */
		return;
	}
	if (survival_peaceful && mob_is_monster(m->kind)) {
		m->active = 0; /* peaceful difficulty clears the hostiles */
		return;
	}
	if (m->effect == 3 && !m->dying && floorf((m->age + ticks) / 50.0f) != floorf(m->age / 50.0f)) m->health = fminf(mob_defs[m->kind].health, m->health + 1.0f);
	m->age += ticks;
	if (m->invuln > 0.0f) m->invuln -= ticks;
	if (m->hurt_time > 0.0f) m->hurt_time -= ticks;
	if (m->by_player && !m->dying && (m->credit -= ticks) <= 0.0f) m->by_player = 0; /* recentlyHit has run out */
	if (m->kind == MOB_ENDER_DRAGON) {
		/* it flies through fire, water and walls alike, and never goes away of itself */
		if (m->dying) dragon_death(m, ticks);
		else mob_dragon_tick(m, ticks, hostile_on);
		return;
	}
	if ((mob_breedable(m->kind) || m->kind == MOB_VILLAGER) && !m->dying) {
		if (m->kind == MOB_VILLAGER) mob_villager_tick(m, ticks);
		/* EntityAgeable: a baby counts up to adulthood, a parent counts its rest down. */
		if (m->grow_age < 0.0f) {
			m->grow_age += ticks;
			if (m->grow_age > 0.0f) m->grow_age = 0.0f;
		} else if (m->grow_age > 0.0f) {
			m->grow_age -= ticks;
			if (m->grow_age < 0.0f) m->grow_age = 0.0f;
		}
		if (m->love > 0.0f) {
			if ((int)(m->love / 10.0f) != (int)((m->love - ticks) / 10.0f)) spawn_heart(m->x + (mob_rand() * 2.0f - 1.0f) * 0.4f, m->y + 0.5f + mob_rand() * mob_defs[m->kind].height, m->z + (mob_rand() * 2.0f - 1.0f) * 0.4f);
			m->love -= ticks;
			mob_breed_tick(m, ticks);
		}
	}
	if (m->kind == MOB_SHEEP && !m->dying) {
		/* EntityAIEatGrass: forty ticks with its head down over tall grass or a grass block, which it eats near the end: that grows its wool back, and a lamb a minute older */
		int bx = floor_to_int(m->x), by = floor_to_int(m->y + 0.1f), bz = floor_to_int(m->z);
		if (m->graze_time > 0.0f) {
			f32 before = m->graze_time;
			m->graze_time -= ticks;
			if (before > 4.0f && m->graze_time <= 4.0f) {
				int eaten = 1;
				if (block_at(bx, by, bz) == BLOCK_TALL_GRASS) set_block(bx, by, bz, BLOCK_AIR);
				else if (block_at(bx, by - 1, bz) == BLOCK_GRASS) set_block(bx, by - 1, bz, BLOCK_DIRT);
				else eaten = 0;
				if (eaten) {
					spawn_break_particles(BLOCK_GRASS, bx, by - 1, bz);
					sound_play_break_at(BLOCK_GRASS, m->x, m->y, m->z);
					m->sheared = 0;
					if (m->grow_age < 0.0f && m->grow_age != MOB_BABY_FOREVER) m->grow_age = fminf(m->grow_age + 1200.0f, 0.0f);
				}
			}
			if (m->graze_time < 0.0f) m->graze_time = 0.0f;
		} else if (m->on_ground && m->state != MOB_FLEE && !m->leash && mob_rand() * (mobs_is_baby(m) ? 50.0f : 1000.0f) < ticks && (block_at(bx, by, bz) == BLOCK_TALL_GRASS || block_at(bx, by - 1, bz) == BLOCK_GRASS)) {
			m->graze_time = 40.0f;
			mob_halt(m);
		}
	}
	if (m->scared > 0.0f) m->scared -= ticks;
	if (m->kind == MOB_WOLF) {
		/* EntityAIBeg: the head tilts at a bone or meat held within eight blocks */
		int item = hand_item(), beg = !m->sitting && dist_sq < 64.0f && (mob_wolf_meat(item) || (!m->tame && item == ITEM_BONE));
		m->beg += ((beg ? 1.0f : 0.0f) - m->beg) * clamp_f(0.4f * ticks, 0.0f, 1.0f);
	}
	if (m->leash && !m->dying) mob_leash_tick(m, ticks);
	if (m->kind == MOB_WOLF && !m->dying) {
		/* EntityWolf: soaked by water or rain, it shakes itself once it is out and standing */
		int bx = floor_to_int(m->x), by = floor_to_int(m->y + 0.5f), bz = floor_to_int(m->z);
		if (m->in_water || weather_rains_on(bx, by, bz)) {
			m->wet = 1;
			m->shaking = 0;
			m->shake = 0.0f;
		} else if (m->wet) {
			if (!m->shaking && m->on_ground && m->path_index >= m->path_len) {
				m->shaking = 1;
				mob_say(m, SOUND_MOB_HURT_BIG); /* mob.wolf.shake */
			}
			if (m->shaking) {
				m->shake += 0.05f * ticks;
				if (m->shake >= 2.0f) {
					m->wet = m->shaking = 0;
					m->shake = 0.0f;
				} else if (m->shake > 0.4f) {
					int drops = (int)(sinf((m->shake - 0.4f) * MOB_PI) * 7.0f * ticks + mob_rand());
					while (drops-- > 0) spawn_splash(m->x + (mob_rand() - 0.5f) * 2.0f * mob_half_width(m), m->y + 0.8f, m->z + (mob_rand() - 0.5f) * 2.0f * mob_half_width(m), 0.0f, 0.0f, 0.0f);
				}
			}
		}
	}
	if (m->kind == MOB_HORSE && !m->dying) {
		int ridden = ridden_mob >= 0 && m == &mobs[ridden_mob];
		/* EntityHorse.onLivingUpdate: now and then it lowers its head to the grass for fifty ticks and stands to eat */
		if (ridden || m->leash == LEASH_PLAYER || m->state == MOB_FLEE) {
			m->graze_time = 0.0f;
		} else if (m->graze_time > 0.0f) {
			m->graze_time += ticks;
			if (m->graze_time > 50.0f) m->graze_time = 0.0f;
		} else if (m->on_ground && mob_rand() * 300.0f < ticks && block_at(floor_to_int(m->x), floor_to_int(m->y) - 1, floor_to_int(m->z)) == BLOCK_GRASS) {
			m->graze_time = 1.0f;
			mob_halt(m);
		}
		m->graze += (m->graze_time > 0.0f ? (1.0f - m->graze) * 0.4f + 0.05f : -(m->graze * 0.4f + 0.05f)) * fminf(ticks, 2.0f);
		m->graze = clamp_f(m->graze, 0.0f, 1.0f);
		if (m->health < m->max_health && mob_rand() * 900.0f < ticks) m->health = fminf(m->health + 1.0f, m->max_health);
		if (m->rear_time > 0.0f) {
			/* EntityHorse.onUpdate: the rearing amount climbs and falls off along a cube */
			m->rear_time -= ticks;
			m->rear += ((1.0f - m->rear) * 0.4f + 0.05f) * ticks;
		} else if (m->rear > 0.0f) {
			m->rear += ((0.8f * m->rear * m->rear * m->rear - m->rear) * 0.6f - 0.05f) * ticks;
		}
		m->rear = clamp_f(m->rear, 0.0f, 1.0f);
		if (!m->tame && ridden_mob >= 0 && m == &mobs[ridden_mob] && mob_rand() * 50.0f < ticks) {
			/* EntityAIRunAroundLikeCrazy: now and then it either gives in or throws its rider */
			if (mob_rand_int(100) < m->temper) {
				m->tame = 1;
				mob_tame_effect(m, 1);
			} else {
				m->temper = (u8)(m->temper > 95 ? 100 : m->temper + 5);
				mobs_dismount();
				m->rear_time = 20.0f;
				mob_say(m, SOUND_MOB_ATTACK); /* angry */
				mob_tame_effect(m, 0);
			}
		}
	}
	if (m->kind == MOB_HORSE) {
		/* EntityHorse: a tail swish now and then, eight ticks long. */
		if (m->swish > 0.0f) {
			m->swish += ticks;
			if (m->swish > 8.0f) m->swish = 0.0f;
		} else if (mob_rand() * 200.0f < ticks) {
			m->swish = 1.0f;
		}
	}
	if (m->dying) {
		/* The death fall: no thinking, only gravity, then the body is removed. */
		m->death_time += ticks;
		if (m->kind != MOB_SQUID && m->kind != MOB_SLIME && m->kind != MOB_MAGMA_CUBE) mob_fall(m, ticks);
		if (m->death_time >= MOB_DEATH_TICKS) mob_finish_death(m);
		return;
	}
	/* EntityLiving.playLivingSound: each tick a mob talks when a 1000-sided die rolls under its counter, which then restarts at -80. */
	if (dist_sq < (m->kind == MOB_GHAST ? 64.0f * 64.0f : MOB_SOUND_RANGE * MOB_SOUND_RANGE)) { /* a ghast moans at volume 10 */
		m->sound_time += ticks;
		if (mob_rand_int(256) == 0) sound_mob_prefetch(mob_voice(m)); /* its clips stay in memory for as long as it is about */
		if (m->sound_time > 0.0f && mob_rand() * 1000.0f < m->sound_time * ticks) {
			m->sound_time = -mob_talk_interval(m->kind);
			if (m->kind != MOB_BAT || mob_rand() < 0.25f) mob_ambient(m);
		}
	}
	if (m->kind == MOB_SQUID) {
		mob_squid_tick(m, ticks, dist_sq);
		return;
	}
	if (m->kind == MOB_BAT) {
		mob_bat_tick(m, ticks, px, py, pz);
		return;
	}
	if (m->kind == MOB_SLIME || m->kind == MOB_MAGMA_CUBE) {
		mob_hopper_tick(m, ticks, px, pz, dist_sq, hostile_on);
		return;
	}
	if (m->kind == MOB_GHAST) {
		mob_ghast_tick(m, ticks, px, py, pz, dist_sq, hostile_on);
		return;
	}
	if (m->kind == MOB_WITHER) { mob_wither_tick(m, ticks, hostile_on); return; }
	if (m->kind == MOB_GIANT || m->kind == MOB_ENDER_CRYSTAL) {
		mob_static_tick(m, d, ticks, py, dx, dz, dist_sq);
		return;
	}
	m->think -= ticks;
	if (m->think <= 0.0f) {
		m->think = dist_sq > MOB_FAR_RANGE * MOB_FAR_RANGE ? MOB_THINK_FAR : MOB_THINK_NEAR;
		mob_think(m, px, py, pz, dist_sq, hostile_on);
	}
	if (m->timer > 0.0f) m->timer -= ticks;
	if (m->attack_cd > 0.0f) m->attack_cd -= ticks;
	if (m->in_water) {
		f32 run[3];
		if (water_current(floor_to_int(m->x), floor_to_int(m->y + 0.4f), floor_to_int(m->z), run)) {
			m->kvx += run[0] * WATER_PUSH * ticks;
			m->kvz += run[2] * WATER_PUSH * ticks;
		}
	}
	if (m->kvx != 0.0f || m->kvz != 0.0f) {
		/* Knockback carries the mob on, damped like the vanilla ground friction of 0.546, or 0.91 in the air. */
		f32 keep = powf(m->in_water ? 0.8f : m->on_ground ? 0.546f : 0.91f, ticks);
		mob_step(m, m->kvx * ticks, m->kvz * ticks);
		m->kvx *= keep;
		m->kvz *= keep;
		if (fabsf(m->kvx) + fabsf(m->kvz) < 0.005f) m->kvx = m->kvz = 0.0f;
	}
	{
		/* a hit pig panics, which outranks the rider's carrot */
		int ridden = ridden_mob >= 0 && m == &mobs[ridden_mob];
		if (ridden && m->kind == MOB_HORSE && m->tame && m->saddled) mob_ride_horse(m, ticks);
		else if (ridden && m->kind == MOB_PIG && hand_item() == ITEM_CARROT_ON_A_STICK && m->state != MOB_FLEE) mob_ride(m, ticks);
		else {
			if (ridden) ride_reset();
			/* a swelling creeper stands where it is */
			if (m->kind == MOB_CREEPER && m->swell > 0) m->pace = 0.0f;
			else if (m->graze_time <= 0.0f && !m->seat) mob_steer(m, d, ticks, px, pz);
		}
	}
	if (m->kind == MOB_BLAZE) mob_blaze_float(m, ticks, py);
	if (m->kind == MOB_SNOW_GOLEM) mob_golem_environment(m, ticks);
	mob_fall(m, ticks);
	if (m->moving && m->on_ground) {
		m->step_distance += m->move_speed * ticks * 0.6f;
		while (m->step_distance >= 1.0f) {
			m->step_distance -= 1.0f;
			if (m->kind == MOB_HORSE && ridden_mob >= 0 && m == &mobs[ridden_mob] && m->horse_type != HORSE_DONKEY && m->horse_type != HORSE_MULE) {
				/* EntityHorse.playStepSound: a ridden horse clops for five strides, then gallops, heard every third */
				if (++m->stride > 8) m->stride = 6;
				if (m->stride <= 5) sound_play_mob_ex(mob_voice(m), SOUND_MOB_WOOD, m->x, m->y, m->z, 1.0f, 0);
				else if (m->stride == 6) {
					sound_play_mob_ex(mob_voice(m), SOUND_MOB_GALLOP, m->x, m->y, m->z, 1.0f, 0);
					if (m->horse_type == 0 && mob_rand_int(10) == 0) sound_play_mob_ex(mob_voice(m), SOUND_MOB_BREATHE, m->x, m->y, m->z, 0.6f, 0);
				}
			} else sound_play_mob_step_at(mob_voice(m), block_at(floor_to_int(m->x), floor_to_int(m->y) - 1, floor_to_int(m->z)), m->x, m->y, m->z);
		}
	} else if (m->moving && m->in_water && m->kind != MOB_SQUID) {
		/* a stroke every block and a half or so */
		m->step_distance += m->last_speed * 0.6f;
		if (m->step_distance >= 1.0f) {
			m->step_distance = 0.0f;
			sound_play_wet_at(0, m->last_speed / (ticks > 0.01f ? ticks : 1.0f), m->x, m->y, m->z);
		}
	} else if (!m->moving) m->stride = 0;
	m->lift -= m->lift * clamp_f(MOB_LIFT_DECAY * ticks, 0.0f, 1.0f);
	k = 0.3f * ticks;
	if (k > 1.0f) k = 1.0f;
	m->walk_amount += (clamp_f(m->move_speed * MOB_LIMB_SCALE, 0.0f, 1.0f) - m->walk_amount) * clamp_f(MOB_LIMB_EASE * ticks, 0.0f, 1.0f);
	m->walk += m->walk_amount * ticks;
	m->air += ((m->on_ground ? 0.0f : 1.0f) - m->air) * k;
	if (ridden_mob >= 0 && m == &mobs[ridden_mob]) m->head_yaw = m->head_pitch = 0.0f;
	else mob_look(m, d, ticks, py, dx, dz, dist_sq);
	mob_combat(m, d, ticks, dist_sq, hostile_on);
	mob_sun_burn(m, ticks);
	if (m->dying) return;
	mob_habits(m, ticks, dist_sq);
	if (m->dying || !m->active) return;
	if (m->active && !m->dying && (mob_touches_cactus(m) || mob_head_in_block(m))) mob_hurt(m, 1.0f);
	if (m->kind == MOB_CHICKEN && !m->dying && !mobs_is_baby(m) && !m->glue) { /* a jockey's mount lays nothing */
		/* EntityChicken.onLivingUpdate: an egg every 6000 to 12000 ticks */
		if (m->egg_time <= 0.0f) m->egg_time = 6000.0f + (f32)mob_rand_int(6000);
		m->egg_time -= ticks;
		if (m->egg_time <= 0.0f) {
			mob_say(m, SOUND_MOB_SPECIAL); /* mob.chicken.plop */
			spawn_entity_item(m->x, m->y + 0.3f, m->z, ITEM_EGG, 1);
			m->egg_time = 0.0f;
		}
	}
}

static int mob_biome_at(int x, int z)
{
	const WorldChunk *chunk = find_chunk(chunk_coordinate(x), chunk_coordinate(z));
	return chunk ? chunk->biome[x & (CHUNK_SIZE - 1)][z & (CHUNK_SIZE - 1)] : -1;
}

/* Solid ground at or near y0 over column x, z, with two free cells above it. */
static int mob_surface(int x, int y0, int z, int *out)
{
	int y;
	for (y = y0 + 6; y >= y0 - 10; --y) {
		if (y < 1 || y + 2 >= CHUNK_HEIGHT) continue;
		if (solid_at(x, y, z) && !(block_def(block_at(x, y, z))->flags & BF_CLEAR) && !mob_blocked(x, y + 1, z) /* nothing spawns on glass */ && !mob_blocked(x, y + 2, z)) {
			*out = y + 1;
			return 1;
		}
	}
	return 0;
}

static Mob *mob_spawn(int kind, f32 x, f32 y, f32 z)
{
	Mob *m = NULL;
	int i;
	for (i = 0; i < MOB_MAX; ++i) {
		if (!mobs[i].active) {
			m = &mobs[i];
			break;
		}
	}
	if (!m) {
		/* The pool is full: make room by dropping the mob farthest from the player, if it is out of sight, so any kind can still appear when asked for. */
		f32 far_sq = 20.0f * 20.0f;
		for (i = 0; i < MOB_MAX; ++i) {
			f32 dx = mobs[i].x - player_x, dz = mobs[i].z - player_z, d2 = dx * dx + dz * dz;
			if (d2 > far_sq && !mobs[i].saddled && !mobs[i].tame && !mobs[i].name && !mobs[i].leash && mobs[i].kind != MOB_VILLAGER && mobs[i].kind != MOB_IRON_GOLEM && mobs[i].kind < MOB_WITHER) {
				far_sq = d2;
				m = &mobs[i];
			}
		}
		if (!m) return NULL;
		if (mob_persists(m)) stash_mob(m);
	}
	memset(m, 0, sizeof(*m));
	sound_mob_prefetch(kind);
	m->active = 1;
	m->kind = (u8)kind;
	m->state = MOB_IDLE;
	m->on_ground = 1;
	m->x = x;
	m->y = y;
	m->z = z;
	m->yaw = mob_rand() * MOB_TWO_PI;
	m->body_yaw = m->yaw;
	m->size = 1;
	if (kind == MOB_VILLAGER) m->variant = (u8)(mob_rand() * 5.0f);
	if ((kind == MOB_ZOMBIE || kind == MOB_PIGZOMBIE) && mob_rand() < 0.05f) m->grow_age = MOB_BABY_FOREVER; /* EntityZombie: one in twenty is a baby */
	mob_equip(m);
	if (kind == MOB_SHEEP) {
		/* EntitySheep.getRandomFleeceColor */
		int roll = mob_rand_int(100);
		m->color = roll < 5 ? 15 : (roll < 10 ? 7 : (roll < 15 ? 8 : (roll < 18 ? 12 : (mob_rand_int(500) == 0 ? 6 : 0))));
	}
	if (kind == MOB_HORSE) {
		/* EntityHorse.onSpawnWithEgg: a coat of seven, one of five markings, and 15 + 0 to 7 + 0 to 8 health. */
		m->variant = (u8)(mob_rand() * 7.0f);
		m->marking = (u8)(mob_rand() * 5.0f);
	}
	if (kind == MOB_SLIME || kind == MOB_MAGMA_CUBE) m->size = (u8)(1 << (int)(mob_rand() * 3.0f));
	m->health = mob_defs[kind].health * (f32)m->size * (f32)m->size;
	if ((kind == MOB_ZOMBIE || kind == MOB_PIGZOMBIE) && m->max_health > 0.0f) m->health = m->max_health; /* a leader */
	if (kind == MOB_HORSE) {
		m->health = m->max_health = horse_health_roll();
		m->jump_strength = horse_jump_roll();
		m->run_speed = horse_speed_roll();
	}
	m->think = mob_rand() * MOB_THINK_NEAR;
	m->timer = mob_idle_ticks();
	m->goal[0] = MOB_NO_GOAL;
	m->shoot_timer = -1.0f;
	if (kind == MOB_SQUID) {
		m->sq_rot_speed = 1.0f / (mob_rand() + 1.0f) * 0.2f;
		m->sq_rot = mob_rand() * MOB_TWO_PI;
	}
	if (kind == MOB_BAT) m->hanging = 1;
	if (kind == MOB_SLIME || kind == MOB_MAGMA_CUBE) m->timer = 10.0f + mob_rand() * 20.0f;
	if (kind == MOB_GHAST) {
		m->wp[0] = m->x;
		m->wp[1] = m->y;
		m->wp[2] = m->z;
	}
	return m;
}

/* EntitySlime.getCanSpawnHere: in the dark of a swamp near sea level, by the moon, or in a slime chunk deep down, in any light. */
static int mob_slime_spawn_ok(int x, int y, int z)
{
	static const f32 moon[8] = { 1.0f, 0.75f, 0.5f, 0.25f, 0.0f, 0.25f, 0.5f, 0.75f };
	JavaRandom rng;
	u32 cx = (u32)chunk_coordinate(x), cz = (u32)chunk_coordinate(z);
	int phase = (int)(ticks_to_millisecs(diff_ticks(day_epoch, gettime())) / DAY_LENGTH_MS % 8);
	if (mob_biome_at(x, z) == BIOME_SWAMPLAND && y > VANILLA_Y(50) && y < VANILLA_Y(70) && mob_rand() < 0.5f && mob_rand() < moon[phase] && mob_spawn_light(x, y, z) <= mob_rand_int(8)) return 1;
	if (y >= VANILLA_Y(40) || mob_rand_int(10) != 0) return 0;
	/* Chunk.getRandomWithSeed, with the overflows of Java's int */
	jrand_set_seed(&rng, ((u64)world_seed + (u64)(s64)(s32)(cx * cx * 4987142u) + (u64)(s64)(s32)(cx * 5947611u) + (u64)((s64)(s32)(cz * cz) * 4392871) + (u64)(s64)(s32)(cz * 389711u)) ^ 987234911u);
	return jrand_next_int(&rng, 10) == 0;
}

/* EntitySkeleton.onSpawnWithEgg: in the Nether four in five are wither skeletons, with a stone sword and nothing on. */
static void make_wither_skeleton(Mob *m)
{
	m->variant = 1;
	memset(m->gear, 0, sizeof m->gear);
	memset(m->found, 0, sizeof m->found);
	m->gear_found = 0;
	m->wield = ITEM_STONE_SWORD;
	mob_give(m, 4, ITEM_STONE_SWORD);
}

static void skeleton_turns(Mob *m)
{
	if (in_nether() && m->kind == MOB_SKELETON && mob_rand_int(5) != 0) make_wither_skeleton(m);
}

/* A villager of a set profession, as a village's houses come with them. */
int mobs_spawn_villager(f32 x, f32 y, f32 z, int profession)
{
	Mob *m = mob_spawn(MOB_VILLAGER, x, y, z);
	if (m) m->variant = (u8)profession;
	return m != NULL;
}

static Mob *mob_from_egg(int kind, f32 x, f32 y, f32 z)
{
	Mob *m;
	if (kind == MOBS_EGG_WITHER_SKELETON) {
		m = mob_spawn(MOB_SKELETON, x, y, z);
		if (m) make_wither_skeleton(m);
		return m;
	}
	if (kind == MOBS_EGG_SKELETON_HORSE || kind == MOBS_EGG_ZOMBIE_HORSE) {
		/* 1.7.10 has these only by command, and untamed nothing can be done with them, so the egg gives a tamed one */
		m = mob_spawn(MOB_HORSE, x, y, z);
		if (!m) return NULL;
		horse_set_type(m, kind == MOBS_EGG_SKELETON_HORSE ? HORSE_SKELETON : HORSE_ZOMBIE);
		m->tame = 1;
		return m;
	}
	if (kind < 0 || kind >= MOB_COUNT) return NULL;
	m = mob_spawn(kind, x, y, z);
	if (m) skeleton_turns(m);
	if (!m || kind != MOB_HORSE) return m;
	/* one egg in ten hatches a donkey, and one horse in five is a foal */
	if (mob_rand_int(10) == 0) horse_set_type(m, HORSE_DONKEY);
	if (mob_rand() < 0.2f) m->grow_age = -MOB_GROW_TICKS;
	return m;
}

void mobs_spawn_egg(int kind, f32 x, f32 y, f32 z)
{
	mob_from_egg(kind, x, y, z);
}

int mobs_use_egg(int kind, u8 name, f32 x, f32 y, f32 z)
{
	Mob *m = mob_from_egg(kind, x, y, z);
	if (!m) return 0;
	if (name && m->kind != MOB_ENDER_CRYSTAL) m->name = name;
	mob_say(m, SOUND_MOB_AMBIENT);
	return 1;
}

void mobs_spawn_baby(int kind, f32 x, f32 y, f32 z)
{
	Mob *m = mob_spawn(kind, x, y, z);
	if (m) m->grow_age = -MOB_GROW_TICKS;
}

/* Mobs that count as monsters for spawn caps and golem targets: the hostile ones, plus pigmen and endermen, which fight only when angered. */
int mob_is_monster(int kind)
{
	return mob_defs[kind].hostile || kind == MOB_PIGZOMBIE || kind == MOB_ENDERMAN;
}

/* Counts of live mobs by group, for the spawn caps. As in 1.7.10 a mob that will never despawn takes no monster's place, and villagers and golems count for nothing. */
typedef struct {
	int near_hostile, hostile, creatures, ocelots, squids, bats, spare;
} MobCounts;

static int mob_is_creature(int kind)
{
	return kind == MOB_PIG || kind == MOB_COW || kind == MOB_SHEEP || kind == MOB_CHICKEN || kind == MOB_WOLF || kind == MOB_OCELOT || kind == MOB_MUSHROOM_COW || kind == MOB_HORSE;
}

static void mob_count(MobCounts *n)
{
	int i;
	memset(n, 0, sizeof *n);
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *o = &mobs[i];
		if (!o->active) {
			++n->spare;
			continue;
		}
		if (o->kind == MOB_SQUID) ++n->squids;
		else if (o->kind == MOB_BAT) ++n->bats;
		else if (mob_is_creature(o->kind)) {
			++n->creatures;
			if (o->kind == MOB_OCELOT) ++n->ocelots;
		} else if (mob_is_monster(o->kind) && !o->gear_found && !o->name) {
			f32 dx = o->x - player_x, dy = o->y - player_y, dz = o->z - player_z;
			++n->hostile;
			if (dx * dx + dy * dy + dz * dz < MOB_ACTIVE_RANGE * MOB_ACTIVE_RANGE) ++n->near_hostile;
		}
	}
}

/* The animals put aside that still count as round here. */
static int stash_creatures(void)
{
	int i, count = 0;
	for (i = 0; i < stash_count; ++i) {
		f32 dx = stash[i].x - player_x, dz = stash[i].z - player_z;
		if (mob_is_creature(stash[i].kind) && dx * dx + dz * dz < STASH_COUNT_RANGE * STASH_COUNT_RANGE) ++count;
	}
	return count;
}

/* Brings back the stashed mobs the player has come near, while there are free places. */
static void stash_restore(f32 px, f32 pz)
{
	int i, slot = 0;
	for (i = stash_count - 1; i >= 0; --i) {
		const MobRecord *r = &stash[i];
		f32 dx = r->x - px, dz = r->z - pz;
		Mob *m;
		const int dragon = in_end() && r->kind == MOB_ENDER_DRAGON, crystal = in_end() && r->kind == MOB_ENDER_CRYSTAL;
		if (dx * dx + dz * dz > STASH_RESTORE_RANGE * STASH_RESTORE_RANGE && !dragon && !crystal) continue;
		if (!dragon && !chunk_in_play(r->x, r->z)) continue;
		while (slot < MOB_MAX && mobs[slot].active) ++slot;
		if (slot >= MOB_MAX) return;
		restoring = 1;
		m = mob_spawn(r->kind, r->x, r->y, r->z);
		restoring = 0;
		if (!m) return;
		m->yaw = m->body_yaw = r->yaw;
		m->health = r->health;
		if (r->kind == MOB_ENDER_DRAGON && m->health <= 0.0f) {
			m->health = 0.0f;
			m->dying = 1; /* it was at its end when the player left */
		}
		m->grow_age = r->grow_age;
		m->variant = r->variant;
		m->marking = r->marking;
		m->color = r->color;
		m->sheared = r->sheared;
		m->saddled = r->saddled;
		m->size = r->size ? r->size : 1;
		m->tame = r->tame;
		m->sitting = r->sitting;
		m->collar = r->collar;
		m->horse_armour = r->horse_armour;
		m->temper = r->temper;
		m->horse_type = r->horse_type;
		m->pack = r->pack <= PACK_MAX ? r->pack : 0;
		/* what the undead wore and held; older records have none, and keep what the spawn gave */
		if (mob_wears_gear(m->kind)) {
			memcpy(m->gear, r->gear, sizeof m->gear);
			for (slot = 0; slot < 4; ++slot)
				if (m->gear[slot] > 5) m->gear[slot] = 0;
			slot = (int)(m - mobs);
			m->gear_found = r->gear_found; m->loots = r->loots; m->wield = r->wield; m->cure_time = r->cure_time;
			memcpy(m->found, r->found, sizeof m->found);
			if (r->max_health > 0.0f) m->max_health = r->max_health; /* a leader stays one */
		}
		m->name = r->name;
		m->leash = r->leash <= LEASH_POST ? r->leash : 0;
		m->post[0] = r->post[0];
		m->post[1] = r->post[1];
		m->post[2] = r->post[2];
		if (r->run_speed > 0.0f) {
			m->max_health = r->max_health;
			m->run_speed = r->run_speed;
			m->jump_strength = r->jump_strength;
		} else if (m->max_health < m->health) {
			m->max_health = m->health; /* a horse from an older save keeps the health it had */
		}
		m->fall_peak = m->y;
		stash[i] = stash[--stash_count];
	}
}

/* ---- natural spawning: SpawnerAnimals and the getCanSpawnHere of each kind ---- */

static int mob_room(void);

typedef enum { SPAWN_MONSTER, SPAWN_CREATURE, SPAWN_BAT, SPAWN_WATER } SpawnGroup;

/* World.getBlockLightValue: block light, or sky light less what the hour and the weather take. Raw levels, not light_color_at, whose curve lifts the dark with the brightness option. Unloaded columns read as lit so nothing spawns there. */
int mob_spawn_light(int x, int y, int z)
{
	int sky = light_level_at(LIGHT_SKY, x, y, z);
	int block = light_level_at(LIGHT_BLOCK, x, y, z);
	if (sky < 0 || block < 0) return 15;
	sky -= sky_dim;
	return sky > block ? sky : block;
}

/* EntityMob.isValidLightLevel: open sky turns half of them away even at night, and of the rest the light, 0 to 7, leaves fewer the brighter it is. A thunderstorm counts as dark. */
static int mob_dark_enough(int x, int y, int z)
{
	int sky = light_level_at(LIGHT_SKY, x, y, z), block;
	if (sky < 0 || sky > mob_rand_int(32)) return 0;
	block = light_level_at(LIGHT_BLOCK, x, y, z);
	sky -= weather_thunder() > 0.9f ? 10 : sky_dim;
	return (sky > block ? sky : block) <= mob_rand_int(8);
}

/* What the kind itself asks of the place. */
static int mob_likes_place(int kind, int x, int y, int z)
{
	int below = block_at(x, y - 1, z);
	switch (kind) {
	case MOB_SLIME:
		return mob_slime_spawn_ok(x, y, z);
	case MOB_OCELOT:
		return mob_rand_int(3) != 0 && y >= VANILLA_Y(63) && (below == BLOCK_GRASS || is_leaves(below));
	case MOB_BAT:
		return y < VANILLA_Y(63) && mob_rand() < 0.5f && mob_spawn_light(x, y, z) <= mob_rand_int(4);
	case MOB_SQUID:
		return y > VANILLA_Y(45) && y < VANILLA_Y(63);
	case MOB_GHAST:
		return mob_rand_int(20) == 0;
	case MOB_SILVERFISH: {
		f32 dx = x + 0.5f - player_x, dy = (f32)y - (player_y - PLAYER_EYE_HEIGHT), dz = z + 0.5f - player_z;
		return dx * dx + dy * dy + dz * dz >= 25.0f;
	}
	case MOB_BLAZE: case MOB_MAGMA_CUBE: case MOB_PIGZOMBIE:
		return 1;
	default:
		if (mob_is_creature(kind)) {
			/* EntityAnimal: grass, and a light over 8 that does not ask for the hour */
			return below == BLOCK_GRASS && (light_level_at(LIGHT_SKY, x, y, z) > 8 || light_level_at(LIGHT_BLOCK, x, y, z) > 8);
		}
		return !mob_is_monster(kind) || mob_dark_enough(x, y, z);
	}
}

/* EntityLiving.getCanSpawnHere: the body touches no block, no fluid (but a squid) and no other mob. */
static int mob_has_room(int kind, int x, int y, int z)
{
	const MobDef *d = &mob_defs[kind];
	f32 fx = x + 0.5f, fz = z + 0.5f;
	int i;
	if (kind != MOB_SQUID && (is_fluid(block_at(x, y, z)) || is_fluid(block_at(x, y + 1, z)) || mob_box_solid(fx, (f32)y, fz, d->half_width, d->height))) return 0;
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *o = &mobs[i];
		f32 reach;
		if (!o->active) continue;
		reach = mob_half_width(o) + d->half_width;
		if (fabsf(o->x - fx) < reach && fabsf(o->z - fz) < reach && o->y < (f32)y + d->height && o->y + mob_box_height(o) > (f32)y) return 0;
	}
	return 1;
}

int mobs_spawner_fits(int kind, int x, int y, int z)
{
	return mob_likes_place(kind, x, y, z) && mob_has_room(kind, x, y, z);
}

/* SpawnerAnimals.canCreatureTypeSpawnAtLocation, on land: a full block that is neither bedrock nor see-through below, and open at foot and head. */
static int mob_footing(int x, int y, int z)
{
	int below, cell;
	if (y < 1 || y + 1 >= CHUNK_HEIGHT) return 0;
	below = block_at(x, y - 1, z);
	if (!block_suffocates(below) || below == BLOCK_BEDROCK || below == BLOCK_ICE) return 0;
	cell = block_at(x, y, z);
	return !block_suffocates(cell) && !is_fluid(cell) && !block_suffocates(block_at(x, y + 1, z));
}

static f32 land_share = -1.0f; /* how much of the ground around the player is not open water, -1 before the first look */

/* The mob caps count the whole loaded land in vanilla. Here they shrink with it, so an island or a shore is not packed with what a continent would hold. */
static void mob_measure_land(f32 px, f32 pz)
{
	int i, dry = 0;
	for (i = 0; i < 8; ++i) {
		f32 angle = mob_rand() * MOB_TWO_PI, dist = sqrtf(mob_rand()) * MOB_ACTIVE_RANGE;
		if (!mob_water_at(floor_to_int(px + cosf(angle) * dist), SEA_LEVEL - 1, floor_to_int(pz + sinf(angle) * dist))) ++dry;
	}
	if (land_share < 0.0f) land_share = (f32)dry / 8.0f;
	else land_share += ((f32)dry / 8.0f - land_share) * 0.25f;
}

static int mob_cap(int full)
{
	int cap = (int)((f32)full * land_share + 0.5f);
	return cap < 2 ? 2 : cap;
}

/* Vanilla keeps 24 blocks from the player and from the world spawn. It does not mind being watched; here nothing appears where the player can see it.
 * Returns 1 when a mob may appear, 0 when it is too near, -1 when it would be seen. */
static int mob_spawn_allowed(f32 x, f32 y, f32 z)
{
	f32 dx = x - player_x, dy = y - (player_y - PLAYER_EYE_HEIGHT), dz = z - player_z;
	f32 sx = x - spawn_x, sz = z - spawn_z, ahead, len, cp;
	if (dx * dx + dy * dy + dz * dz < MOB_SPAWN_NEAR * MOB_SPAWN_NEAR) return 0;
	if (!in_end() && (in_nether() ? y > 40.0f && y < 88.0f : y > (f32)SEA_LEVEL - 4.0f) && sx * sx + sz * sz < MOB_SPAWN_NEAR * MOB_SPAWN_NEAR) return 0;
	if (dx * dx + dz * dz > (MOB_DRAW_RANGE + 1.0f) * (MOB_DRAW_RANGE + 1.0f)) return 1; /* not drawn out there */
	cp = cosf(pitch);
	dy = y + 1.0f - player_y;
	len = sqrtf(dx * dx + dy * dy + dz * dz);
	ahead = (dx * sinf(yaw) * cp + dy * sinf(pitch) + dz * cosf(yaw) * cp) * (view_mode == VIEW_FRONT ? -1.0f : 1.0f);
	/* within sixty degrees of the look, a little past the screen's corners, and nothing in the way */
	return ahead < len * 0.5f || !mob_line_clear(player_x, player_y, player_z, x, y + 1.0f, z) ? 1 : -1;
}

/* The spawnableCreatureList of each biome, with the group size a new land gets. -1 where no animals live. */
static int mob_pick_creature(int biome, int *least, int *most)
{
	int wolf = 0, horse = 0, chicken = 10, r;
	*least = *most = 4;
	switch (biome) {
	case BIOME_MUSHROOM_ISLAND: case BIOME_MUSHROOM_ISLAND_SHORE:
		*most = 8;
		return MOB_MUSHROOM_COW;
	case -1:
	case BIOME_OCEAN: case BIOME_DEEP_OCEAN: case BIOME_FROZEN_OCEAN: case BIOME_RIVER: case BIOME_FROZEN_RIVER:
	case BIOME_BEACH: case BIOME_STONE_BEACH: case BIOME_COLD_BEACH: case BIOME_DESERT: case BIOME_DESERT_HILLS:
	case BIOME_MESA: case BIOME_MESA_PLATEAU: case BIOME_MESA_PLATEAU_F:
	case BIOME_ICE_PLAINS: case BIOME_ICE_PLAINS_SPIKES: case BIOME_ICE_MOUNTAINS:
		return -1;
	case BIOME_FOREST: case BIOME_FOREST_HILLS:
		wolf = 5;
		break;
	case BIOME_TAIGA: case BIOME_TAIGA_HILLS: case BIOME_COLD_TAIGA: case BIOME_COLD_TAIGA_HILLS: case BIOME_MEGA_TAIGA: case BIOME_MEGA_TAIGA_HILLS:
		wolf = 8;
		break;
	case BIOME_PLAINS: case BIOME_SUNFLOWER_PLAINS:
		horse = 5;
		break;
	case BIOME_SAVANNA: case BIOME_SAVANNA_PLATEAU:
		horse = 1;
		break;
	case BIOME_JUNGLE: case BIOME_JUNGLE_HILLS: case BIOME_JUNGLE_EDGE:
		chicken = 20;
		break;
	default:
		break;
	}
	r = mob_rand_int(30 + chicken + wolf + horse);
	if ((r -= 12) < 0) return MOB_SHEEP;
	if ((r -= 10) < 0) return MOB_PIG;
	if ((r -= 8) < 0) return MOB_COW;
	if ((r -= chicken) < 0) return MOB_CHICKEN;
	if ((r -= wolf) < 0) return MOB_WOLF;
	*least = 2;
	*most = 6;
	return MOB_HORSE;
}

/* ChunkProviderHell.getPossibleCreatures: the list of MapGenNetherBridge in a fortress, and between its pieces over its brick, else the biome's. */
static int mob_pick_nether(int x, int y, int z)
{
	const int fortress = fortress_at(x, y, z);
	int r;
	if (fortress == 1 || (fortress && block_at(x, y - 1, z) == BLOCK_NETHER_BRICK)) {
		r = mob_rand_int(28);
		return r < 10 ? MOB_BLAZE : r < 15 ? MOB_PIGZOMBIE : r < 25 ? MOB_SKELETON : MOB_MAGMA_CUBE;
	}
	r = mob_rand_int(151);
	if (r >= 50 && r < 150 && fortress_at(floor_to_int(player_x), floor_to_int(player_y - PLAYER_EYE_HEIGHT), floor_to_int(player_z))) {
		/* The game has room for seventy: there the pigmen of the caves about never keep the fortress itself empty. With a cap this small they would. */
		int i, pigmen = 0;
		for (i = 0; i < MOB_MAX; ++i) pigmen += mobs[i].active && mobs[i].kind == MOB_PIGZOMBIE;
		if (pigmen >= MOB_HOSTILE_NEAR / 3) return -1;
	}
	return r < 50 ? MOB_GHAST : r < 150 ? MOB_PIGZOMBIE : MOB_MAGMA_CUBE;
}

/* The spawnableMonsterList: spider, zombie, skeleton, creeper and slime 100 each, enderman 10, witch 5; a swamp has one more slime, a jungle ocelots at 2, and mushroom islands nothing. */
static int mob_pick_monster(int x, int y, int z, int ocelots)
{
	static const u8 kinds[5] = { MOB_SPIDER, MOB_ZOMBIE, MOB_SKELETON, MOB_CREEPER, MOB_SLIME };
	int biome = mob_biome_at(x, z), jungle = biome == BIOME_JUNGLE || biome == BIOME_JUNGLE_HILLS || biome == BIOME_JUNGLE_EDGE, r;
	if (biome == BIOME_HELL) return mob_pick_nether(x, y, z);
	if (biome == BIOME_SKY) return MOB_ENDERMAN;
	if (biome < 0 || biome == BIOME_MUSHROOM_ISLAND || biome == BIOME_MUSHROOM_ISLAND_SHORE) return -1;
	/* MapGenScatteredFeature.func_143030_a: a witch hut spawns nothing but witches */
	if (biome == BIOME_SWAMPLAND && y > SEA_LEVEL - 4 && structure_witch_hut(x, y, z)) return MOB_WITCH;
	r = mob_rand_int(515 + (biome == BIOME_SWAMPLAND) + 2 * jungle);
	if (r < 500) return kinds[r / 100];
	if (r < 510) return MOB_ENDERMAN;
	if (r < 515) return MOB_WITCH;
	if (!jungle) return MOB_SLIME;
	return ocelots < MOB_OCELOT_CAP ? MOB_OCELOT : -1;
}

/* onSpawnWithEgg for the animals: what the members of a group share, and what each rolls for itself. coat is -1 before the first horse. */
typedef struct { int members, coat, type; } HerdMind;

static void herd_begin(HerdMind *h)
{
	h->members = 0;
	h->coat = -1;
	h->type = mob_rand_int(10) == 0 ? HORSE_DONKEY : HORSE_HORSE;
	pack_zombie = pack_effect = -1;
}

static void herd_join(HerdMind *h, Mob *m)
{
	if (m->kind == MOB_HORSE) {
		/* a herd shares its coat, and one horse in five is a foal */
		if (h->coat < 0) h->coat = m->variant;
		m->variant = (u8)h->coat;
		horse_set_type(m, h->type);
		if (mob_rand() < 0.2f) m->grow_age = -MOB_GROW_TICKS;
	} else if (m->kind == MOB_OCELOT) {
		/* EntityOcelot.onSpawnWithEgg: one in seven has two kittens with it */
		int k;
		if (mob_rand_int(7) != 0) return;
		for (k = 0; k < 2 && mob_room(); ++k) {
			Mob *kitten = mob_spawn(MOB_OCELOT, m->x, m->y, m->z);
			if (kitten) kitten->grow_age = -MOB_GROW_TICKS;
		}
	} else if (h->members > 0 && mob_breedable(m->kind) && mob_rand() < 0.05f) {
		m->grow_age = -MOB_GROW_TICKS; /* EntityAgeable.onSpawnWithEgg */
	}
	++h->members;
}

/* The three packs SpawnerAnimals sends out from one spot: each picks its kind where it first finds a footing, then wanders four steps of up to five blocks on the level. At most `room` mobs appear. */
static void mob_spawn_packs(SpawnGroup group, int x, int y, int z, int room, int ocelots)
{
	int pack, step, made = 0;
	in_pack = 1;
	for (pack = 0; pack < 3; ++pack) {
		int cx = x, cz = z, kind = -1, most = 4, least, seen;
		HerdMind herd;
		herd_begin(&herd);
		for (step = 0; step < 4; ++step) {
			Mob *m;
			cx += mob_rand_int(6) - mob_rand_int(6);
			cz += mob_rand_int(6) - mob_rand_int(6);
			if (group == SPAWN_WATER ? !mob_water_at(cx, y, cz) || !mob_water_at(cx, y - 1, cz) || block_suffocates(block_at(cx, y + 1, cz)) : !mob_footing(cx, y, cz)) continue;
			if (kind < 0) {
				kind = group == SPAWN_WATER ? MOB_SQUID : group == SPAWN_BAT ? MOB_BAT : group == SPAWN_MONSTER ? mob_pick_monster(cx, y, cz, ocelots) : mob_pick_creature(mob_biome_at(cx, cz), &least, &most);
				if (kind < 0) break;
				most = kind == MOB_HORSE ? 6 : kind == MOB_WOLF ? 8 : kind == MOB_GHAST ? 1 : 4; /* getMaxSpawnedInChunk */
			}
			if (!mob_likes_place(kind, cx, y, cz) || !mob_has_room(kind, cx, y, cz)) continue;
			seen = mob_spawn_allowed(cx + 0.5f, (f32)y, cz + 0.5f);
			if (seen < 0) goto done; /* the rest of the pack would come up in view as well */
			if (!seen) continue;
			m = mob_spawn(kind, cx + 0.5f, (f32)y, cz + 0.5f);
			if (!m) goto done;
			skeleton_turns(m);
			herd_join(&herd, m);
			if (++made >= most || made >= room) goto done;
		}
	}
done:
	in_pack = 0;
}

static f32 spawn_from_x, spawn_from_z; /* where the player was at the last look, to tell whether they are on the move */
static int spawn_moving;
static int herds_settled; /* the land the player starts in has its animals */

/* A column round the player at a distance where a mob is of use: past 24 blocks, and inside the range in which mobs act, or just beyond it for a player on the way there. */
static void spawn_column(f32 px, f32 pz, int *x, int *z)
{
	f32 outer = spawn_moving ? MOB_SPAWN_AHEAD : MOB_ACTIVE_RANGE - 1.0f, angle = mob_rand() * MOB_TWO_PI;
	f32 dist = sqrtf(MOB_SPAWN_NEAR * MOB_SPAWN_NEAR + mob_rand() * (outer * outer - MOB_SPAWN_NEAR * MOB_SPAWN_NEAR));
	*x = floor_to_int(px + cosf(angle) * dist);
	*z = floor_to_int(pz + sinf(angle) * dist);
}

/* One floor of a column, each as likely as the next. 1.7.10 throws a height at random and mostly hits rock or air; looking the floors up finds the same places without the misses.
 * Caves far below a player under the open sky are passed over, and so is the surface far above one in a cave: those mobs would only fill the caps. */
static int spawn_floor(int x, int z, int feet, int open, int *out)
{
	const WorldChunk *chunk = find_chunk(chunk_coordinate(x), chunk_coordinate(z));
	int lx = x & (CHUNK_SIZE - 1), lz = z & (CHUNK_SIZE - 1), found = 0, y, end = feet + MOB_SPAWN_REACH;
	if (!chunk || !chunk->light_ready) return 0; /* before its light is in, a chunk looks dark */
	y = feet - MOB_SPAWN_REACH;
	if (y < 1) y = 1;
	if (end > CHUNK_HEIGHT - 2) end = CHUNK_HEIGHT - 2;
	for (; y <= end; ++y) {
		int sky;
		if (!block_suffocates(chunk_block(chunk, lx, y - 1, lz)) || block_suffocates(chunk_block(chunk, lx, y, lz)) || block_suffocates(chunk_block(chunk, lx, y + 1, lz))) continue;
		sky = chunk->light[lx][y][lz] >> 4;
		if (open ? !sky && y < feet - MOB_SPAWN_LAYER : sky && y > feet + MOB_SPAWN_LAYER) continue;
		if (mob_rand_int(++found) == 0) *out = y;
	}
	return found;
}

/* The top of a column for a new herd, World.getTopSolidOrLiquidBlock: leaves do not count. */
static int herd_ground(const WorldChunk *chunk, int lx, int lz)
{
	int y = chunk->sky_open[lx][lz];
	if (y > CHUNK_HEIGHT - 2) y = CHUNK_HEIGHT - 2;
	for (; y > 0; --y) {
		int block = chunk_block(chunk, lx, y, lz);
		if (is_collidable(block) && !is_leaves(block)) break;
	}
	return y + 1;
}

/* SpawnerAnimals.performWorldGenSpawning, where nearly all animals of 1.7.10 come from: one piece of land in ten has a herd from the start. Whether it does follows from the seed, and an edit at the
 * foot of the world, which changes nothing there, notes that it has been handed out, so the animals killed or led away do not come back. Returns 0 when it has to wait for free mob places. */
static int herd_settle(WorldChunk *chunk)
{
	int base_x = chunk->chunk_x * CHUNK_SIZE, base_z = chunk->chunk_z * CHUNK_SIZE, mark_x, mark_z, biome = chunk->biome[8][8], away, noted = 0;
	f32 dx = base_x + 8.0f - player_x, dz = base_z + 8.0f - player_z;
	JavaRandom rng;
	jrand_set_seed(&rng, ((u64)world_seed + (u64)(s64)chunk->chunk_x * 341873128712ull + (u64)(s64)chunk->chunk_z * 132897987541ull) ^ 0x48455244ull);
	mark_x = base_x + jrand_next_int(&rng, CHUNK_SIZE);
	mark_z = base_z + jrand_next_int(&rng, CHUNK_SIZE);
	away = dx * dx + dz * dz > STASH_RESTORE_RANGE * STASH_RESTORE_RANGE;
	while ((f32)jrand_next(&rng, 24) * (1.0f / 16777216.0f) < MOB_HERD_CHANCE) {
		int least, most, kind, count, x, z, from_x, from_z, i, tries, spare = 0;
		HerdMind herd;
		if (!noted) {
			if (block_edited(mark_x, 0, mark_z)) return 1;
			for (i = 0; i < MOB_MAX; ++i) spare += !mobs[i].active;
			if (spare < (away ? 1 : 8 + MOB_SPAWN_SPARE)) return 0;
		}
		kind = mob_pick_creature(biome, &least, &most);
		if (kind < 0) return 1;
		if (!noted && !record_block_edit(mark_x, 0, mark_z, (BlockId)block_at(mark_x, 0, mark_z))) return 1;
		noted = 1;
		count = least + mob_rand_int(1 + most - least);
		from_x = x = mob_rand_int(CHUNK_SIZE);
		from_z = z = mob_rand_int(CHUNK_SIZE);
		in_pack = 1;
		herd_begin(&herd);
		for (i = 0; i < count; ++i) {
			int placed = 0;
			for (tries = 0; tries < 4 && !placed; ++tries) {
				int y = herd_ground(chunk, x, z), wx = base_x + x, wz = base_z + z;
				if (mob_footing(wx, y, wz) && !block_edited(wx, y - 1, wz) && !mob_box_solid(wx + 0.5f, (f32)y, wz + 0.5f, mob_defs[kind].half_width, mob_defs[kind].height) && mob_room()) {
					Mob *m = mob_spawn(kind, wx + 0.5f, (f32)y, wz + 0.5f);
					if (m) {
						herd_join(&herd, m);
						if (away) stash_mob(m); /* it takes no place until the player comes near */
					}
					placed = 1;
				}
				x += mob_rand_int(5) - mob_rand_int(5);
				z += mob_rand_int(5) - mob_rand_int(5);
				while (x < 0 || x >= CHUNK_SIZE || z < 0 || z >= CHUNK_SIZE) {
					x = from_x + mob_rand_int(5) - mob_rand_int(5);
					z = from_z + mob_rand_int(5) - mob_rand_int(5);
				}
			}
		}
		in_pack = 0;
	}
	return 1;
}

/* Gives land that has just been finished its herd: one chunk at a time, all at once only where the player starts. */
static void herds_update(void)
{
	int slot, any = 0;
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		WorldChunk *chunk = chunk_slots[slot];
		if (!chunk->valid || chunk->herd_checked || !chunk->light_ready || find_chunk(chunk->chunk_x, chunk->chunk_z) != chunk) continue;
		any = 1;
		if (!herd_settle(chunk)) continue;
		chunk->herd_checked = 1;
		if (herds_settled) return;
	}
	if (any) herds_settled = 1;
}

#include "end_life.inc"

/* SpawnerAnimals.findChunksForSpawning, a beat at a time. A group that is full costs nothing past the count. */
static void mob_spawn_cycle(f32 px, f32 py, f32 pz)
{
	int feet = floor_to_int(py), open, x, z, y, room;
	MobCounts n;
	if (in_end()) end_populate();
	else if (!in_nether()) herds_update();
	if (spectator_mode) return;
	if (spawn_beat % 5 == 0) {
		f32 dx = px - spawn_from_x, dz = pz - spawn_from_z;
		spawn_moving = dx * dx + dz * dz > 4.0f;
		spawn_from_x = px;
		spawn_from_z = pz;
	}
	if (!has_sky()) land_share = 1.0f;
	else if (spawn_beat % 10 == 0) mob_measure_land(px, pz);
	if (++spawn_beat >= 100) spawn_beat = 0;
	mob_count(&n);
	room = n.spare - MOB_SPAWN_SPARE;
	if (room <= 0) return;
	open = light_level_at(LIGHT_SKY, floor_to_int(px), floor_to_int(player_y), floor_to_int(pz)) != 0;
	/* Monsters come in creative worlds too, as in the real game; they just ignore a creative player. */
	if (!survival_peaceful && n.near_hostile < MOB_HOSTILE_NEAR && n.hostile < MOB_HOSTILE_CAP) {
		spawn_column(px, pz, &x, &z);
		if (spawn_floor(x, z, feet, open, &y)) {
			int near = MOB_HOSTILE_NEAR, all = MOB_HOSTILE_CAP, left;
			if (y > SEA_LEVEL - 4) { /* caves under the sea keep the full count */
				near = mob_cap(near);
				all = mob_cap(all);
			}
			left = near - n.near_hostile < all - n.hostile ? near - n.near_hostile : all - n.hostile;
			if (left > room) left = room;
			if (left > 0) mob_spawn_packs(SPAWN_MONSTER, x, y, z, left, n.ocelots);
		}
	}
	if (!has_sky()) return; /* their biomes list nothing else */
	switch (spawn_beat % 5) {
	case 1:
		if (n.bats >= MOB_BAT_CAP) break;
		spawn_column(px, pz, &x, &z);
		if (spawn_floor(x, z, feet, open, &y) && y < VANILLA_Y(63)) mob_spawn_packs(SPAWN_BAT, x, y, z, MOB_BAT_CAP - n.bats < room ? MOB_BAT_CAP - n.bats : room, 0);
		break;
	case 3:
		/* no squid for a player shut in under the ground, who cannot get to see one */
		if (n.squids >= MOB_SQUID_CAP || !open) break;
		spawn_column(px, pz, &x, &z);
		y = VANILLA_Y(46) + mob_rand_int(17);
		if (mob_water_at(x, y, z)) mob_spawn_packs(SPAWN_WATER, x, y, z, room < 4 ? room : 4, 0);
		break;
	default:
		break;
	}
	/* animals only every 400 ticks, and only where hardly any are left */
	if (spawn_beat == 0 && open && n.creatures + stash_creatures() < MOB_CREATURE_CAP) {
		spawn_column(px, pz, &x, &z);
		if (spawn_floor(x, z, feet, open, &y)) mob_spawn_packs(SPAWN_CREATURE, x, y, z, room, 0);
	}
}

void mobs_reset(void)
{
	boss_bar.time = 0.0f;
	memset(mobs, 0, sizeof(mobs));
	memset(packs, 0, sizeof packs);
	memset(pack_used, 0, sizeof pack_used);
	stash_count = 0;
	stash_timer = 0.0f;
	land_share = -1.0f;
	spawn_beat = 0;
	herds_settled = 0;
	spawn_from_x = player_x;
	spawn_from_z = player_z;
	ridden_mob = -1;
	ride_reset();
	mob_seed = world_seed ^ 0x9e3779b9u;
	if (!mob_seed) mob_seed = 1;
	spawn_timer = 0.0f;
}

/* EntityLivingBase.collideWithNearbyEntities: living things that overlap shove each other apart, twice a pair and tick, by up to a twentieth of a block. The player shoves too but is never moved. */
static void mobs_crowd(f32 ticks)
{
	struct { f32 x, y, z, hw, top; s16 mob; } near[MOB_MAX + 1];
	int i, k, n = 0;
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *m = &mobs[i];
		f32 dx = m->x - player_x, dy = m->y - player_y, dz = m->z - player_z;
		if (!m->active || m->dying || m->kind == MOB_SQUID || m->kind == MOB_BAT || m->kind == MOB_GHAST || m->kind >= MOB_WITHER || dx * dx + dy * dy + dz * dz > 38.0f * 38.0f) continue;
		near[n].x = m->x; near[n].y = m->y; near[n].z = m->z;
		near[n].hw = mob_half_width(m);
		near[n].top = m->y + mob_box_height(m);
		near[n++].mob = (s16)i;
	}
	if (!spectator_mode) {
		near[n].x = player_x; near[n].y = player_y - PLAYER_EYE_HEIGHT; near[n].z = player_z;
		near[n].hw = PLAYER_RADIUS;
		near[n].top = near[n].y + PLAYER_HEIGHT;
		near[n++].mob = -1;
	}
	for (i = 0; i < n; ++i)
		for (k = i + 1; k < n; ++k) {
			f32 dx = near[k].x - near[i].x, dz = near[k].z - near[i].z, reach = near[i].hw + near[k].hw + 0.2f, most, share;
			int a = near[i].mob, b = near[k].mob;
			if (fabsf(dx) >= reach || fabsf(dz) >= reach || near[i].top <= near[k].y || near[k].top <= near[i].y) continue;
			if (b == -1 ? a == ridden_mob : (mobs[a].glue == b + 1 || mobs[b].glue == a + 1)) continue; /* rider and mount */
			most = fmaxf(fabsf(dx), fabsf(dz));
			if (most < 0.01f) continue;
			share = 0.1f * ticks / sqrtf(most) * fminf(1.0f, 1.0f / sqrtf(most));
			if (a != ridden_mob && !mobs[a].seat) mobs_push(a, -dx * share, 0.0f, -dz * share);
			if (b >= 0 && b != ridden_mob && !mobs[b].seat) mobs_push(b, dx * share, 0.0f, dz * share);
		}
}

void mobs_update(f32 ticks)
{
	if (boss_bar.time > 0.0f) boss_bar.time -= ticks;
	int i;
	/* py is the player's feet. Eye height added and taken off again can leave them a hair under the floor, in the block below, where no path leads */
	f32 px = player_x, py = player_y - PLAYER_EYE_HEIGHT + 0.002f, pz = player_z;
	int hostile_on = survival_active && !survival_peaceful;
	searches_left = MOB_SEARCHES_PER_FRAME;
	stash_timer -= ticks;
	if (stash_timer <= 0.0f) {
		stash_timer = 10.0f;
		stash_restore(px, pz);
	}
	sky_dim = sky_subtracted();
	spawn_timer -= ticks;
	if (spawn_timer <= 0.0f) {
		spawn_timer = MOB_SPAWN_BEAT;
		mob_spawn_cycle(px, py, pz);
	}
	for (i = 0; i < MOB_MAX; ++i) {
		if (mobs[i].active) mob_tick(&mobs[i], ticks, px, py, pz, hostile_on);
	}
	mobs_crowd(ticks);
	crit_bursts_update(ticks);
	for (i = 0; i < MOB_MAX; ++i)
		if (mobs[i].active) mob_ride_along(&mobs[i]);
	if (ridden_mob >= 0) {
		const Mob *m = &mobs[ridden_mob];
		if (!m->active) ridden_mob = -1;
		else if (m->dying) mobs_dismount();
		else {
			/* a rearing horse carries its rider back and up */
			f32 back = m->kind == MOB_HORSE ? 0.7f * m->rear : 0.0f;
			player_x = m->x - sinf(m->yaw) * back;
			player_y = m->y + m->lift + (m->kind == MOB_HORSE ? HORSE_SEAT + 0.15f * m->rear : PIG_SEAT) + PIG_SEAT_EYE;
			player_z = m->z - cosf(m->yaw) * back;
		}
	}
}

int mobs_pack(MobRecord *out)
{
	int i, count = 0;
	for (i = 0; i < MOB_MAX; ++i)
		if (mobs[i].active && mob_persists(&mobs[i])) record_mob(&mobs[i], &out[count++]);
	memcpy(&out[count], stash, (size_t)stash_count * sizeof stash[0]);
	return count + stash_count;
}

void mobs_unpack(const u8 *in, int count, int stride)
{
	int i;
	for (i = 0; i < count; ++i) {
		MobRecord r;
		memset(&r, 0, sizeof r);
		memcpy(&r, in + i * stride, (size_t)(stride < (int)sizeof r ? stride : (int)sizeof r));
		if (r.kind >= MOB_COUNT) continue;
		if (r.pack && r.pack <= PACK_MAX) pack_used[r.pack - 1] = 1;
		stash_record(&r);
	}
}

const void *mobs_packs(u32 *bytes)
{
	int i;
	*bytes = sizeof packs;
	for (i = 0; i < PACK_MAX; ++i)
		if (pack_used[i]) return packs;
	return NULL;
}

void mobs_packs_restore(const void *data, u32 bytes)
{
	if (bytes == sizeof packs) memcpy(packs, data, sizeof packs);
}

ItemStack *mobs_pack_slots(int index)
{
	if (index < 0 || index >= MOB_MAX || !mobs[index].active || !mobs[index].pack) return NULL;
	return packs[mobs[index].pack - 1];
}

int mobs_horse_type(int index)
{
	return mobs[index].horse_type;
}

const char *mobs_horse_title(int index)
{
	static const char *const kinds[5] = { "Horse", "Donkey", "Mule", "Zombie Horse", "Skeleton Horse" };
	const Mob *m = &mobs[index];
	if (m->name && name_get(m->name)) return name_get(m->name);
	return kinds[m->horse_type < 5 ? m->horse_type : 0];
}

static int mob_under_crosshair(void);

const char *mobs_name_in_view(f32 at[3])
{
	int i;
	const Mob *m;
	/* the ray is only cast while something has a name */
	for (i = 0; i < MOB_MAX && !(mobs[i].active && mobs[i].name); ++i) {}
	if (i == MOB_MAX) return NULL;
	i = mob_under_crosshair();
	if (i < 0) return NULL;
	m = &mobs[i];
	if (!m->name || m->dying || (ridden_mob == i)) return NULL;
	at[0] = m->x;
	at[1] = m->y + mob_box_height(m) + 0.5f;
	at[2] = m->z;
	return name_get(m->name);
}

/* What a mob carries besides its loot: the lead, and a donkey's chest with everything in it. */
static void mob_release(Mob *m)
{
	int i;
	if (m->leash) mob_unleash(m, 1);
	if (!m->pack) return;
	spawn_entity_item(m->x, m->y + 0.3f, m->z, BLOCK_CHEST, 1);
	for (i = 0; i < PACK_SLOTS; ++i) {
		ItemStack *s = &packs[m->pack - 1][i];
		if (s->count) spawn_entity_flung(m->x, m->y + 0.5f, m->z, s, (mob_rand() - 0.5f) * 0.1f, 0.2f, (mob_rand() - 0.5f) * 0.1f);
		memset(s, 0, sizeof *s);
	}
	pack_used[m->pack - 1] = 0;
	m->pack = 0;
}

/* Slab test of a ray against a mob's hit box. Returns the entry distance when it lies before limit. */
static int mob_ray_hit(const Mob *m, const f32 o[3], const f32 dir[3], f32 limit, f32 *t_out)
{
	f32 lo[3], hi[3], t0 = 0.0f, t1 = limit;
	int k;
	f32 hw = mob_half_width(m);
	if (m->kind == MOB_ENDER_DRAGON) return boss_ray_hit(m, o, dir, 0.0f, limit, t_out);
	lo[0] = m->x - hw; hi[0] = m->x + hw;
	lo[1] = m->y; hi[1] = m->y + mob_box_height(m);
	lo[2] = m->z - hw; hi[2] = m->z + hw;
	for (k = 0; k < 3; ++k) {
		f32 ta, tb;
		if (fabsf(dir[k]) < 1.0e-6f) {
			if (o[k] < lo[k] || o[k] > hi[k]) return 0;
			continue;
		}
		ta = (lo[k] - o[k]) / dir[k];
		tb = (hi[k] - o[k]) / dir[k];
		if (ta > tb) {
			f32 t = ta;
			ta = tb;
			tb = t;
		}
		if (ta > t0) t0 = ta;
		if (tb < t1) t1 = tb;
		if (t0 > t1) return 0;
	}
	*t_out = t0;
	return 1;
}

/* Experience and items of a death, EntityLiving.onDeathUpdate and dropFewItems. Survival only. */
/* What a mob of each material puts on, head first, in the order armor.tpl has them: leather, chain, iron, gold, diamond. */

static void mob_drop(Mob *m, int item, int count)
{
	if (m->looting && item != ITEM_SADDLE) count += mob_rand_int(m->looting + 1);
	if (count > 0) spawn_entity_item(m->x, m->y + 0.3f, m->z, item, count);
}

static int mob_rand_int(int n)
{
	return (int)(mob_rand() * (f32)n);
}

/* what Looting does not add to, or has already */
static void mob_drop_plain(Mob *m, int item, int count)
{
	if (count > 0) spawn_entity_item(m->x, m->y + 0.3f, m->z, item, count);
}

static const u16 horse_armour_items[3] = { ITEM_IRON_HORSE_ARMOR, ITEM_GOLD_HORSE_ARMOR, ITEM_DIAMOND_HORSE_ARMOR };

static void mob_drops(Mob *m)
{
	int cooked = m->burn > 0.0f, xp = 0, loot = m->looting;
	int rare = m->by_player && mob_rand_int(200) - loot < 5; /* dropRareDrop */
	if (!survival_active || (mobs_is_baby(m) && mob_breedable(m->kind))) return;
	switch (m->kind) {
	case MOB_PIG: if (m->saddled) mob_drop(m, ITEM_SADDLE, 1); mob_drop(m, cooked ? ITEM_COOKED_PORKCHOP : ITEM_RAW_PORKCHOP, 1 + mob_rand_int(3)); xp = 1 + mob_rand_int(3); break;
	case MOB_COW:
	case MOB_MUSHROOM_COW:
		mob_drop(m, ITEM_LEATHER, mob_rand_int(3));
		mob_drop(m, cooked ? ITEM_COOKED_BEEF : ITEM_RAW_BEEF, 1 + mob_rand_int(3));
		xp = 1 + mob_rand_int(3);
		break;
	case MOB_HORSE:
		if (m->saddled) mob_drop(m, ITEM_SADDLE, 1);
		if (m->horse_armour) mob_drop_plain(m, horse_armour_items[(m->horse_armour - 1) % 3], 1);
		/* getDropItem: bone from a skeleton, rotten flesh from a zombie, and one time in four nothing */
		if (m->horse_type == HORSE_SKELETON) mob_drop(m, ITEM_BONE, mob_rand_int(3));
		else if (m->horse_type == HORSE_ZOMBIE) mob_drop(m, ITEM_ROTTEN_FLESH, mob_rand_int(4) ? mob_rand_int(3) : 0);
		else mob_drop(m, ITEM_LEATHER, mob_rand_int(3));
		xp = 1 + mob_rand_int(3);
		break;
	case MOB_SHEEP: if (!m->sheared) mob_drop_plain(m, BLOCK_WHITE_WOOL + m->color, 1); xp = 1 + mob_rand_int(3); break;
	case MOB_CHICKEN:
		mob_drop(m, ITEM_FEATHER, mob_rand_int(3));
		mob_drop_plain(m, cooked ? ITEM_COOKED_CHICKEN : ITEM_RAW_CHICKEN, 1);
		xp = 1 + mob_rand_int(3);
		if (m->glue) xp = 10; /* a jockey's mount is worth more */
		break;
	case MOB_ZOMBIE:
		mob_drop(m, ITEM_ROTTEN_FLESH, mob_rand_int(3));
		/* EntityZombie.dropRareDrop: five in two hundred of the player's kills, the only source of carrots and potatoes */
		if (rare) {
			int roll = mob_rand_int(3);
			mob_drop_plain(m, roll == 0 ? ITEM_IRON_INGOT : roll == 1 ? ITEM_CARROT : ITEM_POTATO, 1);
		}
		xp = mobs_is_baby(m) ? 12 : 5;
		break;
	case MOB_PIGZOMBIE:
		mob_drop_plain(m, ITEM_ROTTEN_FLESH, mob_rand_int(2 + loot));
		mob_drop_plain(m, ITEM_GOLD_NUGGET, mob_rand_int(2 + loot));
		if (rare) mob_drop_plain(m, ITEM_GOLD_INGOT, 1);
		xp = 5;
		break;
	case MOB_SKELETON:
		if (m->variant == 1) {
			mob_drop_plain(m, ITEM_COAL, mob_rand_int(3 + loot) - 1);
			mob_drop_plain(m, ITEM_BONE, mob_rand_int(3 + loot));
			if (rare) mob_drop_plain(m, ITEM_SKULL_WITHER, 1);
		} else {
			mob_drop_plain(m, ITEM_ARROW, mob_rand_int(3 + loot));
			mob_drop_plain(m, ITEM_BONE, mob_rand_int(3 + loot));
		}
		xp = 5;
		break;
	case MOB_WITCH: {
		/* EntityWitch.dropFewItems: one to three picks, each up to two of a random reagent. */
		static const int reagents[8] = { ITEM_GLOWSTONE_DUST, ITEM_SUGAR, ITEM_REDSTONE, ITEM_SPIDER_EYE, ITEM_GLASS_BOTTLE, ITEM_GUNPOWDER, ITEM_STICK, ITEM_STICK };
		int picks = 1 + mob_rand_int(3), k;
		for (k = 0; k < picks; ++k) mob_drop(m, reagents[mob_rand_int(8)], mob_rand_int(3));
		if (m->drink && m->by_player && mob_rand() < 0.085f + 0.01f * (f32)m->looting) {
			ItemStack bottle;
			memset(&bottle, 0, sizeof bottle);
			bottle.item = ITEM_POTION;
			bottle.count = 1;
			bottle.wear = m->drink;
			spawn_entity_flung(m->x, m->y + 0.6f, m->z, &bottle, 0.0f, 0.1f, 0.0f);
		}
		xp = 5;
		break;
	}
	case MOB_GIANT: xp = 5; break;
	case MOB_SQUID: mob_drop_plain(m, ITEM_DYE_BLACK, 1 + mob_rand_int(3 + m->looting)); xp = 1 + mob_rand_int(3); break;
	case MOB_WITHER: mob_drop_plain(m, ITEM_NETHER_STAR, 1); xp = 50; break;
	case MOB_CREEPER: mob_drop(m, ITEM_GUNPOWDER, mob_rand_int(3)); xp = 5; break;
	case MOB_SPIDER:
	case MOB_CAVE_SPIDER:
		mob_drop(m, ITEM_STRING, mob_rand_int(3));
		/* one at most, however much Looting */
		if (m->by_player && (mob_rand_int(3) == 0 || mob_rand_int(1 + m->looting) > 0)) spawn_entity_item(m->x, m->y + 0.3f, m->z, ITEM_SPIDER_EYE, 1);
		xp = 5;
		break;
	case MOB_ENDERMAN: mob_drop_plain(m, ITEM_ENDER_PEARL, mob_rand_int(2 + loot)); xp = 5; break;
	case MOB_SILVERFISH: xp = 5; break;
	case MOB_SLIME: if (m->size == 1) mob_drop(m, ITEM_SLIMEBALL, mob_rand_int(3)); xp = m->size; break;
	case MOB_MAGMA_CUBE: if (m->size > 1) mob_drop_plain(m, ITEM_MAGMA_CREAM, mob_rand_int(4) - 2 + mob_rand_int(1 + loot)); xp = m->size; break;
	case MOB_GHAST: mob_drop(m, ITEM_GHAST_TEAR, mob_rand_int(2)); mob_drop(m, ITEM_GUNPOWDER, mob_rand_int(3)); xp = 5; break;
	case MOB_BLAZE:
		if (m->by_player) mob_drop_plain(m, ITEM_BLAZE_ROD, mob_rand_int(2 + loot));
		xp = 10;
		break;
	case MOB_SNOW_GOLEM: mob_drop_plain(m, ITEM_SNOWBALL, mob_rand_int(16)); break;
	case MOB_IRON_GOLEM: mob_drop_plain(m, BLOCK_ROSE, mob_rand_int(3)); mob_drop_plain(m, ITEM_IRON_INGOT, 3 + mob_rand_int(3)); break;
	default: break;
	}
	{
		int i;
		/* EntityLiving.getExperiencePoints: 1 to 3 more for each thing it came with */
		if (xp > 0) {
			for (i = 0; i < 4; ++i)
				if (m->gear[i] && !(m->gear_found >> i & 1)) xp += 1 + mob_rand_int(3);
			if ((m->wield && !(m->gear_found >> 4 & 1)) || (m->kind == MOB_SKELETON && !m->wield)) xp += 1 + mob_rand_int(3);
		}
		for (i = 0; i < 4; ++i)
			if (m->gear[i]) mob_drop_worn(m, gear_items[m->gear[i] - 1][i], &m->found[i], m->gear_found >> i & 1);
		if (m->wield) mob_drop_worn(m, m->wield, &m->found[4], m->gear_found >> 4 & 1);
		else if (m->kind == MOB_SKELETON && m->found[4].item == ITEM_BOW) mob_drop_worn(m, ITEM_BOW, &m->found[4], 0);
	}
	/* Only a kill by the player pays experience. */
	if (xp > 0 && m->by_player) spawn_entity_xp(m->x, m->y + 0.3f, m->z, xp);
}

/* The mob is gone after its death fall. A slime splits here, as EntitySlime.setDead: two to four children of half the size at the corners of the parent. */
static void mob_finish_death(Mob *m)
{
	int kind = m->kind, size = m->size, count, k;
	f32 x = m->x, y = m->y, z = m->z, hw = mob_half_width(m), h = mob_box_height(m);
	/* EntityLiving.onDeathUpdate: twenty grey puffs burst from the body as it vanishes */
	for (k = 0; k < 20; ++k) {
		f32 vx = (mob_rand() + mob_rand() + mob_rand() - 1.5f) * 0.04f, vy = (mob_rand() + mob_rand() + mob_rand() - 1.5f) * 0.04f, vz = (mob_rand() + mob_rand() + mob_rand() - 1.5f) * 0.04f;
		spawn_explode_puff(x + mob_rand() * hw * 2.0f - hw, y + mob_rand() * h, z + mob_rand() * hw * 2.0f - hw, vx, vy, vz);
	}
	mob_release(m);
	m->active = 0;
	if ((kind != MOB_SLIME && kind != MOB_MAGMA_CUBE) || size <= 1) return;
	count = 2 + mob_rand_int(3);
	for (k = 0; k < count; ++k) {
		Mob *child = mob_spawn(kind, x + ((f32)(k % 2) - 0.5f) * (f32)size * 0.25f, y + 0.5f, z + ((f32)(k / 2) - 0.5f) * (f32)size * 0.25f);
		if (!child) break;
		child->size = (u8)(size / 2);
		child->health = (f32)child->size * (f32)child->size;
		child->on_ground = 0;
	}
}

/* EntityLivingBase.knockBack: half the old motion plus 0.4 away from the attacker, and 0.4 up. */
static void mob_knockback(Mob *m, f32 from_x, f32 from_z)
{
	f32 dx = from_x - m->x, dz = from_z - m->z, len = sqrtf(dx * dx + dz * dz);
	if (m->kind == MOB_SQUID || mob_rand() * 100.0f < (f32)m->kb_resist) return;
	if (len < 0.001f) {
		f32 angle = mob_rand() * MOB_TWO_PI;
		dx = sinf(angle);
		dz = cosf(angle);
		len = 1.0f;
	}
	dx /= len;
	dz /= len;
	if (m->kind == MOB_SLIME || m->kind == MOB_MAGMA_CUBE || m->kind == MOB_GHAST || m->kind == MOB_BAT) {
		m->vx = m->vx * 0.5f - dx * 0.4f;
		m->vz = m->vz * 0.5f - dz * 0.4f;
	} else {
		m->kvx = m->kvx * 0.5f - dx * 0.4f;
		m->kvz = m->kvz * 0.5f - dz * 0.4f;
	}
	m->vy = m->vy * 0.5f + 0.4f;
	if (m->vy > 0.4f) m->vy = 0.4f;
	m->on_ground = 0;
	m->hanging = 0;
}

/* EntityLivingBase.attackEntityFrom: 20 ticks of protection follow a hit, and for the first 10 only a bigger hit counts, by the difference. from_x and from_z give the knockback direction when knock is set. */
static int mob_hurt_from(Mob *m, f32 amount, f32 from_x, f32 from_z, int knock, int by_player)
{
	f32 applied = amount;
	int fresh = 0; /* a blow that lands in the protection of the last only takes the difference: no flash, cry or shove */
	if (m->dying) return 0;
	if (m->kind == MOB_ENDER_CRYSTAL) {
		/* EntityEnderCrystal.attackEntityFrom: any blow sets it off; a dragon it was feeding sees to its own loss */
		f32 x = m->x, y = m->y, z = m->z;
		m->active = 0;
		explosion(x, y + 1.0f, z, 6.0f);
		return 1;
	}
	if (m->kind == MOB_WITHER || m->kind == MOB_ENDER_DRAGON) {
		amount = applied = boss_damage(m, amount, by_player, knock);
		if (amount <= 0.0f) return 0;
	}
	if (m->invuln > 10.0f) {
		if (amount <= m->last_damage) return 0;
		applied = amount - m->last_damage;
		m->last_damage = amount;
	} else {
		m->last_damage = amount;
		m->invuln = 20.0f;
		fresh = 1;
	}
	m->love = 0.0f; /* EntityAnimal.attackEntityFrom */
	m->graze_time = 0.0f;
	m->perch = 0;
	if ((knock || boss_blasting) && damage_kind != DMG_MAGIC) applied *= mob_armour_scale(m); /* blows, arrows and blasts, not fire, falls or magic */
	if (mob_wears_gear(m->kind)) {
		int i, thorns = 0;
		applied = ench_protect_worn(m->found, applied, boss_blasting ? DMG_BLAST : damage_kind);
		for (i = 0; i < 4; ++i)
			if (m->gear[i] && ench_level(&m->found[i], EN_THORNS) > thorns) thorns = ench_level(&m->found[i], EN_THORNS);
		if (by_player && knock && thorns && mob_rand() < 0.15f * (f32)thorns) hurt_player(difficulty_scaled_damage(1.0f + (f32)mob_rand_int(4)));
	}
	if (fresh) m->hurt_time = MOB_HURT_TICKS;
	if (by_player) {
		m->by_player = 1;
		m->credit = 100.0f;
		m->alert_until = m->age + 60.0f; /* EntityAIHurtByTarget: a blow gives the player away */
		stat_add(STAT_DEALT, (u32)(amount * 10.0f + 0.5f));
	}
	if (m->kind == MOB_WOLF || m->kind == MOB_OCELOT) {
		m->sitting = 0;
		if (m->kind == MOB_WOLF && by_player && !m->tame) mob_anger_wolves(m);
	}
	if (knock && fresh) mob_knockback(m, from_x, from_z);
	m->health -= applied;
	if (m->health <= 0.0f) {
		if (fresh) mob_say(m, SOUND_MOB_DEATH);
		m->dying = 1;
		if (m->kind == MOB_VILLAGER && (m->color || m->marking)) trader_forget(m->color | m->marking << 8);
		m->death_time = 0.0f;
		m->health = 0.0f;
		mob_drops(m);
		if (m->kind == MOB_VILLAGER || (m->kind == MOB_IRON_GOLEM && !m->tame && by_player)) {
			Village *v = village_near(m->x, m->y, m->z, 32);
			if (v && m->kind == MOB_IRON_GOLEM) village_reputation(v, -5);
			else if (v && by_player) village_reputation(v, -2);
			else if (v && (knock || (fabsf(player_x - m->x) < 16.0f && fabsf(player_z - m->z) < 16.0f))) village_stop_mating(v);
		}
		if (m->by_player && mob_is_monster(m->kind)) achievement_unlock(ACH_KILL_ENEMY);
		if (m->by_player) stat_killed(m->kind);
		if (m->kind == MOB_WITHER && fabsf(player_x - m->x) < 50.0f && fabsf(player_y - m->y) < 100.0f && fabsf(player_z - m->z) < 50.0f) achievement_unlock(ACH_KILL_WITHER);
		return 1;
	}
	if (fresh) mob_say(m, SOUND_MOB_HURT);
	if (fresh && m->kind == MOB_HORSE && mob_rand_int(3) == 0) m->rear_time = 20.0f;
	if (m->kind == MOB_VILLAGER && by_player) {
		Village *v = village_near(m->x, m->y, m->z, 32);
		if (v) {
			village_reputation(v, m->grow_age < 0.0f ? -3 : -1);
			mob_villager_shows(m, VILLAGER_ANGRY);
		}
	}
	if (m->kind == MOB_IRON_GOLEM && by_player && !m->tame) m->anger = 600.0f;
	if (m->kind == MOB_BAT) m->hanging = 0;
	if (m->kind == MOB_SILVERFISH && by_player && m->summon_time <= 0.0f) m->summon_time = 20.0f;
	if (m->kind == MOB_ZOMBIE && by_player) {
		int i;
		m->prey = 0; /* it turns from the villager to whoever struck it */
		mob_call_help(m);
		/* EntityAIHurtByTarget calls for help: every zombie within its follow range knows of the player too */
		for (i = 0; i < MOB_MAX; ++i) {
			Mob *o = &mobs[i];
			if (o->active && !o->dying && o->kind == MOB_ZOMBIE && !o->prey && fabsf(o->x - m->x) < MOB_ZOMBIE_SIGHT_RANGE && fabsf(o->y - m->y) < 10.0f && fabsf(o->z - m->z) < MOB_ZOMBIE_SIGHT_RANGE) o->alert_until = fmaxf(o->alert_until, o->age + 60.0f);
		}
	}
	if (m->kind == MOB_ENDERMAN && by_player) m->anger = MOB_ENDER_ANGER;
	if (by_player && (m->kind == MOB_SPIDER || m->kind == MOB_CAVE_SPIDER)) m->state = MOB_CHASE; /* struck, it turns on the player in any light */
	if (m->kind == MOB_PIGZOMBIE && by_player && survival_active) { /* a creative player is nobody they can harm */
		int i;
		m->summon_time = (f32)mob_rand_int(40); /* zpigangry, each in its own time */
		m->anger = MOB_ANGER_BASE + mob_rand() * MOB_ANGER_BASE;
		for (i = 0; i < MOB_MAX; ++i) {
			Mob *o = &mobs[i];
			f32 dx = o->x - m->x, dy = o->y - m->y, dz = o->z - m->z;
			if (!o->active || o == m || o->kind != MOB_PIGZOMBIE || dx * dx + dy * dy + dz * dz > MOB_ANGER_ALERT * MOB_ANGER_ALERT) continue;
			o->anger = MOB_ANGER_BASE + mob_rand() * MOB_ANGER_BASE;
			o->summon_time = (f32)mob_rand_int(40);
			o->think = 0.0f;
		}
	}
	m->path_len = 0;
	m->path_index = 0;
	m->goal[0] = MOB_NO_GOAL;
	m->think = 0.0f;
	if (m->state == MOB_IDLE && !m->moving) m->turn_before_walk = 1;
	if (mob_is_monster(m->kind)) {
		m->state = MOB_CHASE;
	} else if (m->kind != MOB_VILLAGER && m->kind != MOB_IRON_GOLEM && m->kind != MOB_SNOW_GOLEM && m->kind != MOB_WOLF && m->kind != MOB_OCELOT) {
		m->state = MOB_FLEE;
		m->timer = MOB_FLEE_TICKS;
	}
	if (m->state == MOB_FLEE && !m->moving) m->turn_before_walk = 1;
	return 1;
}

static void mob_hurt(Mob *m, f32 amount)
{
	mob_hurt_from(m, amount, 0.0f, 0.0f, 0, 0);
}

static int mob_wears_gear(int kind) { return kind == MOB_ZOMBIE || kind == MOB_SKELETON || kind == MOB_PIGZOMBIE; }

/* World.func_147462_b, how hard a place has become: from the time played and the moon, nothing in the first hour. */
static f32 mob_regional_factor(void)
{
	static const f32 moon[8] = { 1.0f, 0.75f, 0.5f, 0.25f, 0.0f, 0.25f, 0.5f, 0.75f };
	f32 played = (f32)progress.stats[STAT_PLAYED], age = clamp_f((played - 72000.0f) / 1440000.0f, 0.0f, 1.0f) * 0.25f, factor;
	int phase = (int)(ticks_to_millisecs(diff_ticks(day_epoch, gettime())) / DAY_LENGTH_MS % 8);
	factor = age + clamp_f(played / 3600000.0f, 0.0f, 1.0f) * (world_settings.difficulty == DIFFICULTY_HARD ? 1.0f : 0.75f) + fminf(moon[phase] * 0.25f, age);
	if (world_settings.difficulty <= DIFFICULTY_EASY) factor *= 0.5f;
	return clamp_f(factor, 0.0f, 1.0f);
}

static void mob_glue(Mob *rider, const Mob *under)
{
	rider->glue = (u8)(under - mobs + 1);
	rider->glue_kind = under->kind;
}

/* A rider or mount is only brought when there is a place free: making room could take the mob it is for. */
static int mob_room(void)
{
	int i;
	for (i = 0; i < MOB_MAX; ++i)
		if (!mobs[i].active) return 1;
	return 0;
}

static void mob_give(Mob *m, int slot, int item)
{
	memset(&m->found[slot], 0, sizeof m->found[slot]);
	m->found[slot].item = (u16)item;
	m->found[slot].count = 1;
}

/* EntityLiving.enchantEquipment: what is in the slot may come enchanted, at a level from 5 to 22 by how hard the place is. */
static void mob_enchant(Mob *m, int slot, f32 chance, f32 factor)
{
	if (m->found[slot].count && mob_rand() < chance * factor) ench_apply_random(&m->found[slot], (int)(5.0f + factor * (f32)mob_rand_int(18)));
}

static int halloween(void)
{
	time_t now = time(NULL);
	const struct tm *date = localtime(&now);
	return date && date->tm_mon == 9 && date->tm_mday == 31;
}

/* onSpawnWithEgg: villagers among zombies, what the undead carry and how it is enchanted, the jockeys, and the spiders' potions. */
static void mob_equip(Mob *m)
{
	f32 factor = mob_regional_factor();
	int hard = world_settings.difficulty == DIFFICULTY_HARD, i;
	if (!in_pack) pack_zombie = pack_effect = -1;
	if (m->kind == MOB_SPIDER) {
		if (!restoring && mob_rand_int(100) == 0 && mob_room()) {
			Mob *rider = mob_spawn(MOB_SKELETON, m->x, m->y + 0.7f, m->z);
			if (rider) mob_glue(rider, m);
		}
		if (pack_effect < 0) {
			pack_effect = 0;
			if (hard && mob_rand() < 0.1f * factor) {
				int r = mob_rand_int(5);
				pack_effect = r <= 1 ? 1 : r;
			}
		}
		m->effect = (u8)pack_effect;
		return;
	}
	if (!mob_wears_gear(m->kind)) return;
	m->loots = mob_rand() < 0.55f * factor;
	if (m->kind == MOB_SKELETON && m->variant == 1) {
		m->wield = ITEM_STONE_SWORD;
		mob_give(m, 4, ITEM_STONE_SWORD);
	} else if (m->kind == MOB_PIGZOMBIE) {
		/* EntityPigZombie.addRandomArmor: the sword and nothing else */
		m->wield = ITEM_GOLD_SWORD;
		mob_give(m, 4, ITEM_GOLD_SWORD);
		mob_enchant(m, 4, 0.25f, factor);
	} else {
		if (mob_rand() < 0.15f * factor) {
			static const u8 tier_material[5] = { 0, 3, 1, 2, 4 }; /* vanilla's tiers run leather, gold, chain, iron, diamond */
			int tier = mob_rand_int(2);
			for (i = 0; i < 3; ++i)
				if (mob_rand() < 0.095f) ++tier;
			for (i = 0; i < 4; ++i) {
				if (i > 0 && mob_rand() < (hard ? 0.1f : 0.25f)) break;
				m->gear[i] = (u8)(1 + tier_material[tier]);
				mob_give(m, i, gear_items[m->gear[i] - 1][i]);
			}
		}
		if (m->kind == MOB_SKELETON) mob_give(m, 4, ITEM_BOW);
		else if (mob_rand() < (hard ? 0.05f : 0.01f)) {
			m->wield = mob_rand_int(3) == 0 ? ITEM_IRON_SWORD : ITEM_IRON_SHOVEL;
			mob_give(m, 4, m->wield);
		}
		mob_enchant(m, 4, 0.25f, factor);
		for (i = 0; i < 4; ++i) mob_enchant(m, i, 0.5f, factor);
	}
	if (!m->gear[0] && halloween() && mob_rand() < 0.25f) mob_give(m, 0, mob_rand() < 0.1f ? BLOCK_JACK_O_LANTERN : BLOCK_PUMPKIN);
	if (m->kind == MOB_SKELETON) return;
	/* a zombie's and pigman's own attributes */
	m->reinforce = mob_rand() * 0.1f;
	if (m->kind == MOB_ZOMBIE) {
		if (pack_zombie < 0) pack_zombie = (m->grow_age < 0.0f) | (mob_rand() < 0.05f) << 1;
		m->grow_age = pack_zombie & 1 ? MOB_BABY_FOREVER : 0.0f;
		m->variant = (u8)(pack_zombie >> 1 & 1);
	}
	m->breaker = mob_rand() < factor * 0.1f;
	m->kb_resist = (u8)(mob_rand() * 5.0f + 0.5f);
	{
		f32 reach = mob_rand() * 1.5f * factor;
		if (reach > 1.0f) m->sight_bonus = reach;
	}
	if (mob_rand() < factor * 0.05f) {
		/* the leader: twice to five times the health, far readier to call for help, and a door breaker */
		m->reinforce += mob_rand() * 0.25f + 0.5f;
		m->max_health = mob_defs[m->kind].health * (2.0f + mob_rand() * 3.0f);
		m->breaker = 1;
	}
	/* a baby zombie on a chicken: one in twenty takes one that is near, one in twenty brings its own */
	if (!restoring && m->kind == MOB_ZOMBIE && m->grow_age < 0.0f) {
		Mob *bird = NULL;
		if (mob_rand() < 0.05f) {
			for (i = 0; i < MOB_MAX && !bird; ++i) {
				Mob *o = &mobs[i];
				if (o->active && !o->dying && o->kind == MOB_CHICKEN && !o->glue && fabsf(o->x - m->x) < 5.0f && fabsf(o->z - m->z) < 5.0f && fabsf(o->y - m->y) < 3.0f) bird = o;
			}
		} else if (mob_rand() < 0.05f && mob_room()) bird = mob_spawn(MOB_CHICKEN, m->x, m->y, m->z);
		if (bird) mob_glue(bird, m);
	}
}

/* A jockey moves as one: the second of the pair takes its place from the first. */
static void mob_ride_along(Mob *m)
{
	Mob *o;
	if (m->seat) {
		f32 at[3];
		if (m->dying || !carts_seat(m->seat - 1, (int)(m - mobs), at)) {
			m->seat = 0;
			m->y += 0.8f; /* it steps out above the cart */
			m->fall_peak = m->y;
		} else {
			m->x = at[0]; m->y = at[1]; m->z = at[2];
			m->vy = 0.0f;
			m->fall_peak = m->y;
			m->moving = 0;
			m->walk_amount = 0.0f;
		}
		return;
	}
	if (!m->glue) return;
	o = &mobs[m->glue - 1];
	if (!o->active || o->dying || o->kind != m->glue_kind) { m->glue = 0; return; }
	m->x = o->x;
	m->z = o->z;
	if (m->kind == MOB_CHICKEN) {
		m->y = o->y;
		m->yaw = m->body_yaw = o->body_yaw;
		m->walk = o->walk;
		m->walk_amount = o->walk_amount;
		o->lift = 0.525f; /* the zombie sits on top */
	} else {
		m->y = o->y + 0.175f; /* it sits, see MA_LEG */
	}
	m->vy = 0.0f;
	m->fall_peak = m->y;
}

/* How much of a blow gets through: the armour worn, over the two points a zombie's hide has. */
static f32 mob_armour_scale(const Mob *m)
{
	static const u8 barding[4] = { 0, 5, 7, 11 };
	int i, points = m->kind == MOB_ZOMBIE || m->kind == MOB_PIGZOMBIE ? 2 : m->kind == MOB_MAGMA_CUBE ? m->size * 3 : m->kind == MOB_HORSE ? barding[m->horse_armour & 3] : 0;
	for (i = 0; i < 4; ++i)
		if (m->gear[i]) points += item_def(gear_items[m->gear[i] - 1][i])->armor;
	if (points > 20) points = 20;
	return (f32)(25 - points) / 25.0f;
}

/* EntityLiving.dropEquipment: found things come back as they were and for certain; its own 85 times in 1000 when the player struck it, well used, enchantments and all. */
static void mob_drop_worn(const Mob *m, int item, const ItemStack *kept, int found)
{
	ItemStack stack;
	int uses = item_def(item)->durability;
	if (!found && !(m->by_player && mob_rand() < 0.085f + 0.01f * (f32)m->looting)) return;
	if (kept->item == item) {
		stack = *kept;
	} else {
		memset(&stack, 0, sizeof stack);
		stack.item = (u16)item;
	}
	stack.count = 1;
	if (!found && uses > 1) {
		int k = uses - 25 > 1 ? uses - 25 : 1, used = uses - mob_rand_int(mob_rand_int(k) + 1);
		item_set_used(&stack, used > k ? k : used < 1 ? 1 : used);
	}
	spawn_entity_flung(m->x, m->y + 0.6f, m->z, &stack, 0.0f, 0.1f, 0.0f);
}

/* Keeps a picked up stack as it lay, wear and enchantments and name. */
static void mob_take(ItemStack *into, const Entity *e)
{
	memset(into, 0, sizeof *into);
	into->item = e->item;
	into->count = 1;
	into->wear = e->wear;
	memcpy(into->ench, e->ench, sizeof into->ench);
	into->repair = e->repair;
	into->name = e->name;
}

/* EntityLiving.onLivingUpdate with canPickUpLoot: a better piece or blade lying at its feet is taken up, and the old one let go. */
static void mob_loot(Mob *m)
{
	int i, slot;
	for (i = 0; i < ENTITY_MAX; ++i) {
		Entity *e = &entities[i];
		const ItemDef *def;
		if (!e->active || e->kind != ENTITY_ITEM || e->age < 0.5f) continue;
		if (fabsf(e->x - m->x) > 1.3f || fabsf(e->z - m->z) > 1.3f || fabsf(e->y - m->y) > 1.5f) continue;
		def = item_def(e->item);
		if (def->armor_slot) {
			int material;
			slot = def->armor_slot - 1;
			for (material = 0; material < 5 && gear_items[material][slot] != e->item; ++material) {}
			if (material == 5 || (m->gear[slot] && item_def(gear_items[m->gear[slot] - 1][slot])->armor >= def->armor)) continue;
			if (m->gear[slot]) mob_drop_worn(m, gear_items[m->gear[slot] - 1][slot], &m->found[slot], m->gear_found >> slot & 1);
			m->gear[slot] = (u8)(1 + material);
			m->gear_found |= (u8)(1u << slot);
			mob_take(&m->found[slot], e);
		} else if (m->kind == MOB_ZOMBIE && def->tool && def->attack > 0 && (!m->wield || item_def(m->wield)->attack < def->attack)) {
			if (m->wield) mob_drop_worn(m, m->wield, &m->found[4], m->gear_found >> 4 & 1);
			m->wield = e->item;
			m->gear_found |= 16;
			mob_take(&m->found[4], e);
		} else continue;
		sound_play_pop();
		if (--e->count == 0) e->active = 0;
		return;
	}
}

/* EntityAIBreakDoor: on hard a breaker takes twelve seconds to knock a wooden door in. */
static void mob_break_door(Mob *m, f32 ticks)
{
	int x = floor_to_int(m->x + sinf(m->yaw) * 0.7f), y = floor_to_int(m->y + 0.1f), z = floor_to_int(m->z + cosf(m->yaw) * 0.7f), block = block_at(x, y, z);
	if (world_settings.difficulty != DIFFICULTY_HARD || !m->breaker || m->state != MOB_CHASE || !(block_def(block)->flags & BF_DOOR) || block == BLOCK_IRON_DOOR) {
		m->door_time = 0.0f;
		return;
	}
	if (mob_rand() * 20.0f < ticks) mob_say(m, SOUND_MOB_ATTACK); /* mob.zombie.wood */
	m->door_time += ticks;
	if (m->door_time < 240.0f) return;
	mob_say(m, SOUND_MOB_DEATH_BIG); /* mob.zombie.woodbreak */
	spawn_break_particles(block, x, y, z);
	set_block(x, y, z, BLOCK_AIR);
	if (block_at(x, y + 1, z) == block) set_block(x, y + 1, z, BLOCK_AIR);
	m->door_time = 0.0f;
}

/* EntityZombie.attackEntityFrom on hard: a struck zombie may bring another out of the ground seven to forty blocks off. */
static void mob_call_help(Mob *m)
{
	int tries;
	if (world_settings.difficulty != DIFFICULTY_HARD || mob_rand() >= m->reinforce) return;
	for (tries = 0; tries < 50; ++tries) {
		int x = floor_to_int(m->x) + (7 + mob_rand_int(34)) * (mob_rand_int(3) - 1), y = floor_to_int(m->y) + (7 + mob_rand_int(34)) * (mob_rand_int(3) - 1), z = floor_to_int(m->z) + (7 + mob_rand_int(34)) * (mob_rand_int(3) - 1);
		Mob *other;
		/* solid footing, light under ten, and room free of blocks, fluid and the player */
		if (y <= 0 || y >= CHUNK_HEIGHT - 2 || !solid_at(x, y - 1, z) || mob_spawn_light(x, y, z) >= 10 || mob_box_solid(x + 0.5f, (f32)y, z + 0.5f, 0.3f, 1.95f) || is_fluid(block_at(x, y, z)) || is_fluid(block_at(x, y + 1, z))) continue;
		if (fabsf(x + 0.5f - player_x) < 0.6f && fabsf(z + 0.5f - player_z) < 0.6f && fabsf((f32)y - (player_y - PLAYER_EYE_HEIGHT)) < 1.95f) continue;
		other = mob_spawn(MOB_ZOMBIE, x + 0.5f, (f32)y, z + 0.5f);
		if (!other) return;
		m->reinforce -= 0.05f;
		other->reinforce -= 0.05f;
		other->alert_until = other->age + 60.0f;
		other->state = MOB_CHASE;
		return;
	}
}

/* EntityZombie.convertToVillager: the cure has run its course. */
static void mob_cure(Mob *m)
{
	mob_say(m, SOUND_MOB_HURT_BIG); /* mob.zombie.unfect */
	if (m->grow_age < 0.0f) m->grow_age = -MOB_GROW_TICKS;
	m->kind = MOB_VILLAGER;
	m->variant = (u8)(mob_rand() * 5.0f);
	m->health = m->max_health = mob_defs[MOB_VILLAGER].health;
	m->color = m->marking = 0;
	m->wield = 0;
	memset(m->gear, 0, sizeof m->gear);
	m->cure_time = m->burn = m->anger = 0.0f;
	m->state = MOB_IDLE;
	m->path_len = 0;
}

/* EntityLivingBase.addPotionEffect and isPotionApplicable */
void mobs_effect(int index, int fx, int ticks, int amp)
{
	Mob *m;
	f32 *left;
	int undead;
	if (index < 0 || index >= MOB_MAX || !mobs[index].active) return;
	m = &mobs[index];
	undead = m->kind == MOB_ZOMBIE || m->kind == MOB_SKELETON || m->kind == MOB_PIGZOMBIE;
	if (m->kind == MOB_WITHER || m->kind == MOB_ENDER_DRAGON || m->kind == MOB_ENDER_CRYSTAL) return;
	if ((fx == FX_POISON || fx == FX_REGEN) && undead) return;
	if (fx == FX_POISON && (m->kind == MOB_SPIDER || m->kind == MOB_CAVE_SPIDER)) return;
	left = fx == FX_SPEED ? &m->swift_time : fx == FX_SLOWNESS ? &m->slow_time : fx == FX_STRENGTH ? &m->strength_time : fx == FX_REGEN ? &m->regen_time
		: fx == FX_POISON ? &m->poison_time : fx == FX_INVIS ? &m->invis_time : fx == FX_WEAKNESS ? &m->weak_time : fx == FX_FIRE_RES ? &m->fireproof_time
		: fx == FX_WATER_BREATH ? &m->breath_time : NULL;
	if (!left) return;
	/* a stronger one takes over, a longer one of the same strength extends it */
	if (*left <= 0.0f) m->fx_strong &= ~(1u << fx);
	else if (amp < (int)(m->fx_strong >> fx & 1) || (amp == (int)(m->fx_strong >> fx & 1) && (f32)ticks <= *left)) return;
	*left = (f32)ticks;
	if (amp) m->fx_strong |= 1u << fx;
}

/* 0 without the effect, else its level */
static int mob_fx_level(const Mob *m, int fx, f32 left)
{
	return left > 0.0f ? 1 + (int)(m->fx_strong >> fx & 1) : 0;
}

/* EntityWitch.onLivingUpdate: it drinks against fire, wounds, and a target that is far off. */
static void mob_witch_drink(Mob *m, f32 ticks, f32 dist_sq)
{
	if (m->fireproof_time > 0.0f) { m->fireproof_time -= ticks; m->burn = 0.0f; }
	if (m->swift_time > 0.0f) m->swift_time -= ticks;
	if (m->breath_time > 0.0f) m->breath_time -= ticks;
	if (mob_rand() < 7.5e-4f * ticks) {
		/* entity state 15: a flurry of purple witch magic over its hat */
		int i, n = 10 + mob_rand_int(35);
		for (i = 0; i < n; ++i) {
			u32 tone = (u32)((mob_rand() * 0.5f + 0.35f) * 255.0f);
			spawn_spell(m->x + mob_gauss() * 0.13f, m->y + mob_box_height(m) + 0.5f + mob_gauss() * 0.13f, m->z + mob_gauss() * 0.13f, 0.0f, 0.0f, 0.0f, tone << 16 | tone, 1);
		}
	}
	if (m->drink) {
		m->drink_time -= ticks;
		if (m->drink_time > 0.0f) return;
		if (m->drink == POT_FIRE_RES) m->fireproof_time = 3600.0f;
		else if (m->drink == POT_SWIFT) m->swift_time = 3600.0f;
		else if (m->drink == POT_BREATH) m->breath_time = 3600.0f;
		else m->health = fminf(m->health + 4.0f, mob_defs[MOB_WITCH].health);
		m->drink = 0;
		return;
	}
	if (m->breath_time <= 0.0f && mob_water_at(floor_to_int(m->x), floor_to_int(m->y + mob_box_height(m) * 0.85f), floor_to_int(m->z)) && mob_rand() < 0.15f * ticks) m->drink = POT_BREATH;
	else if (m->burn > 0.0f && m->fireproof_time <= 0.0f && mob_rand() < 0.15f * ticks) m->drink = POT_FIRE_RES;
	else if (m->health < mob_defs[MOB_WITCH].health && mob_rand() < 0.05f * ticks) m->drink = POT_HEAL;
	else if (m->state == MOB_CHASE && m->swift_time <= 0.0f && dist_sq > 121.0f && mob_rand() < 0.25f * ticks) m->drink = POT_SWIFT;
	if (m->drink) m->drink_time = 32.0f;
}

static int enderman_can_carry(int block)
{
	return block == BLOCK_GRASS || block == BLOCK_DIRT || block == BLOCK_SAND || block == BLOCK_GRAVEL || block == BLOCK_DANDELION || block == BLOCK_ROSE || (block >= BLOCK_BLUE_ORCHID && block <= BLOCK_OXEYE_DAISY) || block == BLOCK_BROWN_MUSHROOM
		|| block == BLOCK_RED_MUSHROOM || block == BLOCK_TNT || block == BLOCK_CACTUS || block == BLOCK_CLAY || block == BLOCK_PUMPKIN || block == BLOCK_MELON || block == BLOCK_MYCELIUM;
}

static int is_monster_egg(int block)
{
	return block >= BLOCK_STONE_MONSTER_EGG && block <= BLOCK_CHISELED_STONE_BRICK_MONSTER_EGG;
}

/* BlockSilverfish.onBlockDestroyedByPlayer and dropBlockAsItemWithChance: a silverfish comes out where the block was. */
void mobs_hatch_egg(int x, int y, int z)
{
	mob_spawn(MOB_SILVERFISH, x + 0.5f, (f32)y, z + 0.5f);
	spawn_mob_puffs(x + 0.5f, (f32)y, z + 0.5f, 0.15f, 0.7f);
}

/* EntitySilverfish.updateEntityActionState: 20 ticks after a blow it breaks open infested blocks within 10 across and 5 up and down, nearest first,
 * stopping at each with an even chance; idle with no path, it tries to creep into the block on one face, else sets off walking. Returns 1 when it has gone in. */
static int mob_silverfish(Mob *m, f32 ticks)
{
	static const s8 faces[6][3] = { { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 }, { -1, 0, 0 }, { 1, 0, 0 } };
	int x = floor_to_int(m->x), y = floor_to_int(m->y), z = floor_to_int(m->z);
	if (m->summon_time > 0.0f) {
		int dx, dy, dz;
		m->summon_time -= ticks;
		if (m->summon_time > 0.0f) return 0;
		/* 0, 1, -1, 2, -2 and so on */
		for (dy = 0; dy <= 5 && dy >= -5; dy = dy <= 0 ? 1 - dy : -dy)
			for (dx = 0; dx <= 10 && dx >= -10; dx = dx <= 0 ? 1 - dx : -dx)
				for (dz = 0; dz <= 10 && dz >= -10; dz = dz <= 0 ? 1 - dz : -dz) {
					if (!is_monster_egg(block_at(x + dx, y + dy, z + dz))) continue;
					spawn_break_particles(block_at(x + dx, y + dy, z + dz), x + dx, y + dy, z + dz);
					set_block(x + dx, y + dy, z + dz, BLOCK_AIR);
					mobs_hatch_egg(x + dx, y + dy, z + dz);
					if (mob_rand() < 0.5f) return 0;
				}
		return 0;
	}
	if (m->state == MOB_IDLE && !m->name) {
		const s8 *f = faces[mob_rand_int(6)];
		int bx = x + f[0], by = floor_to_int(m->y + 0.5f) + f[1], bz = z + f[2], block = block_at(bx, by, bz), egg;
		egg = block == BLOCK_STONE ? BLOCK_STONE_MONSTER_EGG : block == BLOCK_COBBLESTONE ? BLOCK_COBBLESTONE_MONSTER_EGG : block == BLOCK_STONEBRICK ? BLOCK_STONE_BRICK_MONSTER_EGG
			: block == BLOCK_MOSSY_STONEBRICK ? BLOCK_MOSSY_STONE_BRICK_MONSTER_EGG : block == BLOCK_CRACKED_STONEBRICK ? BLOCK_CRACKED_STONE_BRICK_MONSTER_EGG
			: block == BLOCK_CARVED_STONEBRICK ? BLOCK_CHISELED_STONE_BRICK_MONSTER_EGG : 0;
		if (egg) {
			set_block(bx, by, bz, (BlockId)egg);
			spawn_mob_puffs(m->x, m->y, m->z, mob_half_width(m), mob_box_height(m));
			mob_release(m);
			m->active = 0;
			return 1;
		}
		if (mob_pick_cell(m, &bx, &by, &bz)) {
			m->state = MOB_WANDER;
			mob_path_to(m, bx, by, bz);
		}
	}
	return 0;
}

/* EntityEnderman: a look held for five ticks sets it off, unless through a pumpkin; then it jumps aside when watched up close and after a foe that keeps away. */
static void mob_enderman_watch(Mob *m, f32 ticks, f32 dist_sq)
{
	int hunted = survival_active && !survival_peaceful && dist_sq < 64.0f * 64.0f;
	int stared = hunted && armor[0].item != BLOCK_PUMPKIN && mob_stared_at(m, player_x, player_y - PLAYER_EYE_HEIGHT, player_z);
	if (dist_sq < 16.0f * 16.0f) {
		/* two motes of portal a tick, seen from within sixteen blocks */
		int i, n = (int)(2.0f * ticks + mob_rand());
		for (i = 0; i < n; ++i) spawn_portal(m->x + (mob_rand() - 0.5f) * 2.0f * mob_half_width(m), m->y - 0.25f + mob_rand() * mob_box_height(m), m->z + (mob_rand() - 0.5f) * 2.0f * mob_half_width(m),
			(mob_rand() - 0.5f) * 2.0f, -mob_rand(), (mob_rand() - 0.5f) * 2.0f);
	}
	if (m->anger <= 0.0f) {
		if (!stared) { m->stare = 0.0f; return; }
		if (m->stare <= 0.0f) mob_say(m, SOUND_MOB_SPECIAL_BIG); /* mob.endermen.stare */
		m->stare += ticks;
		if (m->stare >= 5.0f) {
			m->stare = 0.0f;
			m->anger = MOB_ENDER_ANGER;
			mob_say(m, SOUND_MOB_ATTACK); /* the scream */
		}
		return;
	}
	if (!hunted) return;
	if (stared) {
		m->chase_delay = 0.0f;
		if (dist_sq < 16.0f) mob_enderman_teleport(m);
	} else if (dist_sq > 256.0f) {
		m->chase_delay += ticks;
		if (m->chase_delay >= 30.0f) {
			/* teleportToEntity: sixteen blocks nearer, give or take */
			f32 dx = m->x - player_x, dy = m->y + 1.45f - player_y, dz = m->z - player_z, d = sqrtf(dx * dx + dy * dy + dz * dz);
			int x = floor_to_int(m->x + (mob_rand() - 0.5f) * 8.0f - dx / d * 16.0f), z = floor_to_int(m->z + (mob_rand() - 0.5f) * 8.0f - dz / d * 16.0f), gy;
			if (mob_surface(x, floor_to_int(m->y + (f32)(mob_rand_int(16) - 8) - dy / d * 16.0f), z, &gy)) {
				mob_enderman_jump(m, x + 0.5f, (f32)gy, z + 0.5f);
				m->chase_delay = 0.0f;
			}
		}
	} else m->chase_delay = 0.0f;
}

/* The per tick odds and ends of a few mobs: water that burns, and what an enderman and a witch do on their own. */
static void mob_habits(Mob *m, f32 ticks, f32 dist_sq)
{
	int x = floor_to_int(m->x), y = floor_to_int(m->y), z = floor_to_int(m->z), wet;
	if (m->kind == MOB_WITCH) mob_witch_drink(m, ticks, dist_sq);
	if (m->weak_time > 0.0f) m->weak_time -= ticks;
	if (m->slow_time > 0.0f) m->slow_time -= ticks;
	if (m->strength_time > 0.0f) m->strength_time -= ticks;
	if (m->invis_time > 0.0f) m->invis_time -= ticks;
	if (m->kind != MOB_WITCH) { /* the witch's drinking counts these down itself */
		if (m->fireproof_time > 0.0f) { m->fireproof_time -= ticks; m->burn = 0.0f; }
		if (m->swift_time > 0.0f) m->swift_time -= ticks;
		if (m->breath_time > 0.0f) m->breath_time -= ticks;
	}
	if (m->regen_time > 0.0f) {
		int every = 50 >> (mob_fx_level(m, FX_REGEN, m->regen_time) - 1);
		if (floorf((m->regen_time - ticks) / (f32)every) != floorf(m->regen_time / (f32)every)) mobs_heal((int)(m - mobs), 1.0f);
		m->regen_time -= ticks;
	}
	if (m->poison_time > 0.0f) {
		int every = 25 >> (mob_fx_level(m, FX_POISON, m->poison_time) - 1);
		int bite = floorf((m->poison_time - ticks) / (f32)every) != floorf(m->poison_time / (f32)every);
		m->poison_time -= ticks;
		if (bite && m->health > 1.0f) mob_hurt(m, fminf(1.0f, m->health - 1.0f));
	}
	/* EntityLivingBase.onEntityUpdate: 300 ticks of air and 20 more, then 2 damage every 20. Water mobs, the iron golem and the wither never drown. */
	if (m->kind != MOB_SQUID && m->kind != MOB_IRON_GOLEM && m->kind != MOB_WITHER && m->breath_time <= 0.0f && mob_water_at(x, floor_to_int(m->y + mob_box_height(m) * 0.85f), z)) {
		m->under += ticks / (f32)(1 + (mob_wears_gear(m->kind) ? ench_level(&m->found[0], EN_RESPIRATION) : 0));
		if (m->under >= 320.0f) {
			m->under = 300.0f;
			mob_hurt(m, 2.0f);
			if (m->dying) return;
		}
	} else m->under = 0.0f;
	/* the swirls of a potion on it, one tick in two, or in fifteen for the unseen */
	{
		int brew = m->effect == 1 || m->swift_time > 0.0f ? POT_SWIFT : m->effect == 2 || m->strength_time > 0.0f ? POT_STRENGTH : m->effect == 3 || m->regen_time > 0.0f ? POT_REGEN : m->effect == 4 || m->invis_time > 0.0f ? POT_INVIS
			: m->fireproof_time > 0.0f ? POT_FIRE_RES : m->breath_time > 0.0f ? POT_BREATH : m->poison_time > 0.0f ? POT_POISON : m->slow_time > 0.0f ? POT_SLOW : m->weak_time > 0.0f ? POT_WEAK : -1;
		if (brew >= 0 && mob_rand() * (brew == POT_INVIS ? 15.0f : 2.0f) < ticks)
			spawn_spell(m->x + (mob_rand() - 0.5f) * 2.0f * mob_half_width(m), m->y + mob_rand() * mob_box_height(m), m->z + (mob_rand() - 0.5f) * 2.0f * mob_half_width(m), 0.0f, 0.0f, 0.0f, potion_color(brew), 0);
	}
	if (m->kind == MOB_ZOMBIE && m->cure_time > 0.0f) {
		m->cure_time -= ticks;
		if (mob_rand() < 0.01f * ticks) {
			/* EntityZombie.getConversionTimeBoost: iron bars and beds close by speed it along */
			int dx, dy, dz, seen = 0;
			for (dx = -4; dx < 4 && seen < 14; ++dx)
				for (dy = -4; dy < 4 && seen < 14; ++dy)
					for (dz = -4; dz < 4 && seen < 14; ++dz) {
						int block = block_at(x + dx, y + dy, z + dz);
						if (block != BLOCK_IRON_BARS && block != BLOCK_BED) continue;
						if (mob_rand() < 0.3f) m->cure_time -= 1.0f;
						++seen;
					}
		}
		if (m->cure_time <= 0.0f) { mob_cure(m); return; }
	}
	if (m->kind == MOB_PIGZOMBIE && m->summon_time > 0.0f) {
		m->summon_time -= ticks;
		if (m->summon_time <= 0.0f) mob_say_at(m, SOUND_MOB_ATTACK, 1.8f);
	}
	if (m->kind == MOB_ZOMBIE) mob_break_door(m, ticks);
	if (m->kind == MOB_SILVERFISH && mob_silverfish(m, ticks)) return;
	if (m->loots && mob_rand() * 5.0f < ticks) mob_loot(m);
	if (m->kind == MOB_IRON_GOLEM && m->on_ground && m->path_index < m->path_len && mob_rand() * 5.0f < ticks)
		spawn_foot_particle(m->x, m->y, m->z, 2.0f * mob_half_width(m), 4.0f * (mob_rand() - 0.5f), 0.5f, 4.0f * (mob_rand() - 0.5f)); /* EntityIronGolem kicks up the ground it walks on */
	if (m->kind == MOB_BLAZE) {
		/* EntityBlaze.onLivingUpdate: it crackles and sheds two puffs of smoke a tick */
		int i, n = (int)(2.0f * ticks + mob_rand());
		for (i = 0; i < n; ++i) spawn_smoke(m->x + (mob_rand() - 0.5f) * 2.0f * mob_half_width(m), m->y + mob_rand() * mob_box_height(m), m->z + (mob_rand() - 0.5f) * 2.0f * mob_half_width(m), 0.0f, 0.0f, 0.0f, 2.5f);
		if (mob_rand() * 24.0f < ticks && dist_sq < 16.0f * 16.0f) sound_play_fire(m->x, m->y, m->z);
	}
	if (m->kind != MOB_BLAZE && m->kind != MOB_SNOW_GOLEM && m->kind != MOB_ENDERMAN) return;
	wet = m->in_water || weather_rains_on(x, y + 1, z);
	if (wet) mob_hurt(m, 1.0f);
	if (m->dying || m->kind != MOB_ENDERMAN) return;
	/* EntityEnderman.onLivingUpdate: wet or alight it jumps away, and in full daylight it now and then leaves */
	if (wet || m->burn > 0.0f || (sky_subtracted() < 4 && light_level_at(LIGHT_SKY, x, y + 1, z) >= 15 && mob_rand() * 25.0f < ticks)) {
		m->anger = 0.0f;
		m->state = MOB_IDLE;
		/* one try in two finds a place there; wet or alight it tries every tick, the daylight's chance was taken above */
		if (mob_rand() < (wet || m->burn > 0.0f ? 0.5f * ticks : 0.5f)) mob_enderman_teleport(m);
		return;
	}
	mob_enderman_watch(m, ticks, dist_sq);
	if (!m->carried) {
		if (mob_rand() * 20.0f < ticks) {
			int bx = floor_to_int(m->x - 2.0f + mob_rand() * 4.0f), by = floor_to_int(m->y + mob_rand() * 3.0f), bz = floor_to_int(m->z - 2.0f + mob_rand() * 4.0f), block = block_at(bx, by, bz);
			if (enderman_can_carry(block)) {
				m->carried = (u16)block;
				set_block(bx, by, bz, BLOCK_AIR);
			}
		}
	} else if (mob_rand() * 2000.0f < ticks) {
		int bx = floor_to_int(m->x - 1.0f + mob_rand() * 2.0f), by = floor_to_int(m->y + mob_rand() * 2.0f), bz = floor_to_int(m->z - 1.0f + mob_rand() * 2.0f);
		if (block_at(bx, by, bz) == BLOCK_AIR && solid_at(bx, by - 1, bz)) {
			set_block(bx, by, bz, m->carried);
			m->carried = 0;
		}
	}
}

int mobs_carried(int index, f32 at[3], f32 *yaw_out)
{
	const Mob *m = &mobs[index];
	if (!m->active || m->kind != MOB_ENDERMAN || !m->carried) return 0;
	at[0] = m->x + sinf(m->body_yaw) * 0.55f;
	at[1] = m->y + 1.3f;
	at[2] = m->z + cosf(m->body_yaw) * 0.55f;
	*yaw_out = m->body_yaw;
	return m->carried;
}

void mobs_deflected_hit(int index, f32 amount)
{
	if (index < 0 || index >= MOB_MAX || !mobs[index].active) return;
	mob_hurt_from(&mobs[index], amount, 0.0f, 0.0f, 0, 1);
}

/* Segment against every mob box grown by margin. Returns the nearest mob index. */
int mobs_segment_hit(const f32 a[3], const f32 b[3], f32 margin, int ignore, f32 *t_out)
{
	f32 d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
	f32 best = 2.0f;
	int i, k, found = -1;
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *m = &mobs[i];
		f32 lo[3], hi[3], t0 = 0.0f, t1 = 1.0f;
		int miss = 0;
		if (!m->active || m->dying || i == ignore || i == ridden_mob) continue;
		if (m->kind == MOB_ENDER_DRAGON) {
			if (boss_ray_hit(m, a, d, margin, 1.0f, &t0) && t0 < best) { best = t0; found = i; }
			continue;
		}
		lo[0] = m->x - mob_half_width(m) - margin; hi[0] = m->x + mob_half_width(m) + margin;
		lo[1] = m->y - margin; hi[1] = m->y + mob_box_height(m) + margin;
		lo[2] = m->z - mob_half_width(m) - margin; hi[2] = m->z + mob_half_width(m) + margin;
		for (k = 0; k < 3 && !miss; ++k) {
			f32 ta, tb;
			if (fabsf(d[k]) < 1.0e-7f) {
				if (a[k] < lo[k] || a[k] > hi[k]) miss = 1;
				continue;
			}
			ta = (lo[k] - a[k]) / d[k];
			tb = (hi[k] - a[k]) / d[k];
			if (ta > tb) {
				f32 t = ta;
				ta = tb;
				tb = t;
			}
			if (ta > t0) t0 = ta;
			if (tb < t1) t1 = tb;
			if (t0 > t1) miss = 1;
		}
		if (!miss && t0 < best) {
			best = t0;
			found = i;
		}
	}
	if (found >= 0) *t_out = best;
	return found;
}

/* EntityEnderman.teleportTo: the sound at both ends and a trail of portal motes between them. */
static void mob_enderman_jump(Mob *m, f32 x, f32 y, f32 z)
{
	int i;
	mob_say(m, SOUND_MOB_SPECIAL); /* the portal sound plays where it left and where it lands */
	if ((m->x - player_x) * (m->x - player_x) + (m->z - player_z) * (m->z - player_z) < 16.0f * 16.0f || (x - player_x) * (x - player_x) + (z - player_z) * (z - player_z) < 16.0f * 16.0f)
		for (i = 0; i < 128; ++i) {
			f32 t = (f32)i / 127.0f;
			spawn_portal(m->x + (x - m->x) * t + (mob_rand() - 0.5f) * 1.2f, m->y + (y - m->y) * t + mob_rand() * 2.9f, m->z + (z - m->z) * t + (mob_rand() - 0.5f) * 1.2f,
				(mob_rand() - 0.5f) * 0.2f, (mob_rand() - 0.5f) * 0.2f, (mob_rand() - 0.5f) * 0.2f);
		}
	m->x = x;
	m->y = y;
	m->z = z;
	m->path_len = 0;
	m->goal[0] = MOB_NO_GOAL;
	mob_say(m, SOUND_MOB_SPECIAL);
}

/* EntityEnderman.teleportRandomly: a free spot within 32 blocks, tried a few times. */
static void mob_enderman_teleport(Mob *m)
{
	int tries, gy;
	for (tries = 0; tries < 8; ++tries) {
		int x = floor_to_int(m->x + (mob_rand() - 0.5f) * 64.0f), z = floor_to_int(m->z + (mob_rand() - 0.5f) * 64.0f);
		if (!mob_surface(x, floor_to_int(m->y), z, &gy)) continue;
		mob_enderman_jump(m, x + 0.5f, (f32)gy, z + 0.5f);
		return;
	}
}

/* Hit by a projectile or blast flying along (dx, dz): the shove follows its heading. An enderman shrugs off projectiles and blinks away. */
void mobs_ignite(int index, f32 ticks)
{
	if (index >= 0 && index < MOB_MAX && mobs[index].active && mobs[index].burn < ticks) mobs[index].burn = ticks;
}

/* EntityLightningBolt: mobs within three blocks are hurt and set alight, and a pig turns into a zombie pigman. */
void mobs_lightning(f32 x, f32 y, f32 z)
{
	int i;
	for (i = 0; i < MOB_MAX; ++i) {
		Mob *m = &mobs[i];
		if (!m->active || fabsf(m->x - x) > 3.0f || fabsf(m->z - z) > 3.0f || fabsf(m->y - y) > 6.0f) continue;
		if (m->kind == MOB_PIG) {
			f32 mx = m->x, my = m->y, mz = m->z;
			if (ridden_mob == i) { ridden_mob = -1; ride_reset(); }
			m->active = 0;
			mob_spawn(MOB_PIGZOMBIE, mx, my, mz);
			continue;
		}
		mob_hurt_from(m, 5.0f, x, z, 0, 0);
		mobs_ignite(i, 160.0f);
		if (m->kind == MOB_CREEPER) m->variant = 1; /* EntityCreeper.onStruckByLightning: charged */
	}
}

/* EntityWither below half health: arrows glance off its armour. */
int mobs_deflects_arrows(int index)
{
	return index >= 0 && index < MOB_MAX && mobs[index].active && mobs[index].kind == MOB_WITHER && mobs[index].health <= mob_defs[MOB_WITHER].health * 0.5f;
}

void mobs_arrow_damage(int index, f32 amount, f32 dx, f32 dz)
{
	if (index < 0 || index >= MOB_MAX || !mobs[index].active) return;
	if (mobs[index].kind == MOB_ENDERMAN) {
		mob_enderman_teleport(&mobs[index]);
		return;
	}
	mob_hurt_from(&mobs[index], amount, mobs[index].x - dx, mobs[index].z - dz, 1, 0);
}

/* Entity.addVelocity: adds motion, as an explosion or a Knockback blow does. Walkers keep it in their shove velocity, which fades like a slide. */
void mobs_push(int index, f32 vx, f32 vy, f32 vz)
{
	Mob *m;
	if (index < 0 || index >= MOB_MAX || !mobs[index].active) return;
	m = &mobs[index];
	if (m->kind == MOB_SQUID) return;
	if (m->kind == MOB_SLIME || m->kind == MOB_MAGMA_CUBE || m->kind == MOB_GHAST || m->kind == MOB_BAT) {
		m->vx += vx;
		m->vz += vz;
	} else {
		m->kvx += vx;
		m->kvz += vz;
	}
	m->vy += vy;
	if (vy > 0.0f) {
		m->on_ground = 0;
		m->hanging = 0;
	}
}

f32 mobs_half_width(int index)
{
	return index >= 0 && index < MOB_MAX ? mob_half_width(&mobs[index]) : 0.0f;
}

void mobs_hurt_from(int index, f32 amount, f32 from_x, f32 from_z, int by_player)
{
	if (index < 0 || index >= MOB_MAX || !mobs[index].active) return;
	if (by_player) mobs_pets_attack(&mobs[index]);
	mob_hurt_from(&mobs[index], amount, from_x, from_z, 1, by_player);
}

/* Blast damage: not by the player, and knocked away from the blast only when a mob set it off (a creeper is the attacker, TNT has none). */
void mobs_hurt_blast(int index, f32 amount, f32 from_x, f32 from_z, int knock)
{
	if (index < 0 || index >= MOB_MAX || !mobs[index].active) return;
	bosses[index].head_hit = 0; /* a blast catches the body */
	if (knock && mobs[index].kind == MOB_WOLF) amount = (amount + 1.0f) * 0.5f; /* EntityWolf: half of what comes from no player */
	boss_blasting = 1;
	mob_hurt_from(&mobs[index], amount, from_x, from_z, knock, 0);
	boss_blasting = 0;
}

/* Attack damage of the selected item: 1 bare handed, 4 plus the material for swords, 3 for axes, 2 for pickaxes, 1 for shovels. */
static f32 mob_held_damage(void)
{
	const ItemDef *def = item_def(hand_item());
	/* the player's own point of attack, plus what the weapon or tool adds */
	return effect_attack(MOB_PLAYER_HIT + (f32)def->attack);
}

/* Fist hit on the mob under the crosshair, when it is nearer than the targeted block. */
/* The live mob under the crosshair within reach, nearer than the targeted block, or -1. */
static int mob_under_crosshair(void)
{
	f32 origin[3], dir[3], limit = MOB_REACH, t = 0.0f;
	int i, best = -1;
	if (spectator_mode) return -1;
	origin[0] = player_x;
	origin[1] = player_y;
	origin[2] = player_z;
	dir[0] = sinf(yaw) * cosf(pitch);
	dir[1] = sinf(pitch);
	dir[2] = cosf(yaw) * cosf(pitch);
	if (target_valid) {
		f32 bx = target_x + 0.5f - origin[0], by = target_y + 0.5f - origin[1], bz = target_z + 0.5f - origin[2];
		f32 block_dist = sqrtf(bx * bx + by * by + bz * bz);
		if (block_dist < limit) limit = block_dist;
	}
	for (i = 0; i < MOB_MAX; ++i) {
		if (!mobs[i].active || mobs[i].dying || i == ridden_mob) continue;
		if (mob_ray_hit(&mobs[i], origin, dir, limit, &t)) {
			best = i;
			limit = t;
		}
	}
	return best;
}

/* Fleece colour of a dye item, EntitySheep: wool colour is 15 minus the dye damage. */
int mobs_dye_colour(int item);
static int mob_dye_colour(int item)
{
	switch (item) {
	case ITEM_DYE_BLACK: return 15;
	case ITEM_DYE_RED: return 14;
	case ITEM_DYE_GREEN: return 13;
	case ITEM_DYE_BROWN: return 12;
	case ITEM_DYE_BLUE: return 11;
	case ITEM_DYE_PURPLE: return 10;
	case ITEM_DYE_CYAN: return 9;
	case ITEM_DYE_SILVER: return 8;
	case ITEM_DYE_GRAY: return 7;
	case ITEM_DYE_PINK: return 6;
	case ITEM_DYE_LIME: return 5;
	case ITEM_DYE_YELLOW: return 4;
	case ITEM_DYE_LIGHT_BLUE: return 3;
	case ITEM_DYE_MAGENTA: return 2;
	case ITEM_DYE_ORANGE: return 1;
	case ITEM_DYE_WHITE: return 0;
	default: return -1;
	}
}

int mobs_dye_colour(int item)
{
	return mob_dye_colour(item);
}

/* EntityPlayer.interactWith on the mob under the crosshair. Food puts an adult in love or speeds a baby up by a tenth of what it has left, shears take a sheep's wool, a dye recolours it. */
/* EntityWolf.interact */
static int mob_use_wolf(Mob *m)
{
	int item = hand_item(), dye = mob_dye_colour(item);
	if (!m->tame) {
		if (item != ITEM_BONE || m->anger > 0.0f) return 0;
		if (survival_active) consume_hand_item();
		if (mob_rand_int(3) == 0) {
			m->tame = m->sitting = 1;
			m->health = 20.0f;
			m->collar = 14; /* red */
			m->prey = 0;
			mob_halt(m);
			mob_tame_effect(m, 1);
		} else {
			mob_tame_effect(m, 0);
		}
		return 1;
	}
	if (mob_wolf_meat(item) && m->health < 20.0f) {
		m->health = fminf(20.0f, m->health + (f32)item_def(item)->food);
		if (survival_active) consume_hand_item();
		return 1;
	}
	if (dye >= 0 && dye != m->collar) {
		m->collar = (u8)dye;
		if (survival_active) consume_hand_item();
		return 1;
	}
	if (mob_wolf_meat(item)) return 0; /* breeding */
	m->sitting = !m->sitting;
	m->prey = 0;
	m->follow = 0;
	m->state = MOB_IDLE;
	m->think = 0.0f;
	mob_halt(m);
	return 1;
}

/* EntityOcelot.interact */
static int mob_use_cat(Mob *m)
{
	int item = hand_item();
	if (!m->tame) {
		f32 dx = m->x - player_x, dz = m->z - player_z;
		/* only a cat that is coming for the fish, under three blocks off */
		if (!mob_fish(item) || m->follow != MOB_GOAL_FISH || dx * dx + dz * dz >= 9.0f) return 0;
		if (survival_active) consume_hand_item();
		if (mob_rand_int(3) == 0) {
			m->tame = m->sitting = 1;
			m->variant = (u8)(1 + mob_rand_int(3)); /* black, red or siamese */
			m->follow = 0;
			mob_halt(m);
			mob_tame_effect(m, 1);
		} else {
			mob_tame_effect(m, 0);
		}
		return 1;
	}
	if (mob_fish(item)) return 0; /* breeding */
	m->sitting = !m->sitting;
	m->follow = 0;
	m->state = MOB_IDLE;
	m->think = 0.0f;
	mob_halt(m);
	return 1;
}

/* EntityHorse.interact */
static int mob_use_horse(Mob *m, int index)
{
	static const struct { u16 item; u8 heal; u16 grow; u8 temper; } foods[] = {
		{ ITEM_WHEAT, 2, 60, 3 }, { ITEM_SUGAR, 1, 30, 3 }, { ITEM_BREAD, 7, 180, 3 }, { BLOCK_HAY_BLOCK, 20, 180, 0 },
		{ ITEM_APPLE, 3, 60, 3 }, { ITEM_GOLDEN_CARROT, 4, 60, 5 }, { ITEM_GOLDEN_APPLE, 10, 240, 10 },
	};
	int item = hand_item(), baby = mobs_is_baby(m), i;
	/* an untamed undead horse takes no notice */
	if (!m->tame && m->horse_type >= HORSE_ZOMBIE) return 0;
	if (m->tame && !baby && player_sneaking()) {
		container_open_horse(index);
		return 1;
	}
	if (item == BLOCK_CHEST && m->tame && !baby && !m->pack && (m->horse_type == HORSE_DONKEY || m->horse_type == HORSE_MULE)) {
		for (i = 0; i < PACK_MAX && pack_used[i]; ++i) {}
		if (i < PACK_MAX) {
			pack_used[i] = 1;
			memset(packs[i], 0, sizeof packs[i]);
			m->pack = (u8)(i + 1);
			sound_play_mob_at(MOB_CHICKEN, SOUND_MOB_SPECIAL, m->x, m->y, m->z); /* mob.chickenplop */
			if (survival_active) consume_hand_item();
		}
		return 1;
	}
	if (item) {
		for (i = 0; i < 3; ++i) {
			if (item != horse_armour_items[i] || m->horse_type != HORSE_HORSE) continue;
			if (!m->tame) {
				m->rear_time = 20.0f;
				mob_say(m, SOUND_MOB_ATTACK);
			} else {
				container_open_horse(index); /* it goes on in the horse's own screen */
			}
			return 1;
		}
		for (i = 0; i < (int)(sizeof foods / sizeof foods[0]); ++i) {
			int used = 0;
			if (item != foods[i].item) continue;
			if (m->health < m->max_health) {
				m->health = fminf(m->max_health, m->health + (f32)foods[i].heal);
				used = 1;
			}
			if (baby) {
				m->grow_age = fminf(0.0f, m->grow_age + (f32)foods[i].grow * 20.0f);
				used = 1;
			}
			if (foods[i].temper && (used || !m->tame) && m->temper < 100) {
				m->temper = (u8)(m->temper + foods[i].temper > 100 ? 100 : m->temper + foods[i].temper);
				used = 1;
			}
			if ((item == ITEM_GOLDEN_CARROT || item == ITEM_GOLDEN_APPLE) && m->tame && m->horse_type <= HORSE_DONKEY && m->grow_age == 0.0f) {
				m->love = MOB_LOVE_TICKS;
				mob_tame_effect(m, 1);
				used = 1;
			}
			if (used) {
				sound_play_eat();
				if (survival_active) consume_hand_item();
				return 1;
			}
			break;
		}
		if (!m->tame) {
			/* an unbroken horse will have nothing but food from a hand */
			m->rear_time = 20.0f;
			mob_say(m, SOUND_MOB_ATTACK);
			return 1;
		}
		if (item == ITEM_SADDLE && !m->saddled && !baby) {
			container_open_horse(index);
			return 1;
		}
	}
	if (!baby) mob_mount(index);
	return 1;
}

int mobs_use_view(void)
{
	int index = mob_under_crosshair();
	Mob *m;
	int dye;
	if (index < 0) return 0;
	m = &mobs[index];
	/* EntityLiving.interactFirst: the lead comes before anything the mob itself does */
	if (m->leash == LEASH_PLAYER) {
		mob_unleash(m, survival_active);
		return 1;
	}
	/* EntityAgeable.interact: the egg of an animal's own kind gives it a child */
	if (hand_spawn_egg() == m->kind && (mob_breedable(m->kind) || m->kind == MOB_VILLAGER)) {
		Mob *child = mob_spawn(m->kind, m->x, m->y, m->z);
		if (!child) return 1;
		child->grow_age = -MOB_GROW_TICKS;
		if (inventory[hotbar_selection].name) child->name = inventory[hotbar_selection].name;
		if (survival_active) consume_hand_item();
		return 1;
	}
	if (hand_item() == ITEM_NAME_TAG && inventory[hotbar_selection].name && m->kind != MOB_ENDER_CRYSTAL && !(m->kind == MOB_VILLAGER && m->grow_age >= 0.0f)) { /* a grown villager only wants to trade */
		m->name = inventory[hotbar_selection].name;
		if (survival_active) consume_hand_item();
		return 1;
	}
	if (hand_item() == ITEM_LEAD && !m->leash && mob_leashable(m)) {
		m->leash = LEASH_PLAYER;
		if (survival_active) consume_hand_item();
		return 1;
	}
	if (m->kind == MOB_VILLAGER && m->grow_age >= 0.0f) {
		int profession, id = mobs_trader(index, &profession);
		container_open_trade(id, profession);
		return 1;
	}
	if (m->kind == MOB_HORSE) return mob_use_horse(m, index);
	if (m->kind == MOB_WOLF && mob_use_wolf(m)) return 1;
	if (m->kind == MOB_OCELOT && mob_use_cat(m)) return 1;
	/* a saddled pig that will not eat now is mounted instead */
	if (mob_breedable(m->kind) && mob_can_love(m) && mob_breeding_item(m->kind, hand_item()) && !(m->saddled && (m->grow_age > 0.0f || (m->grow_age == 0.0f && m->love > 0.0f)))) {
		if (m->grow_age == 0.0f && m->love <= 0.0f) {
			int k;
			m->love = MOB_LOVE_TICKS;
			for (k = 0; k < 7; ++k) spawn_heart(m->x + (mob_rand() * 2.0f - 1.0f) * 0.4f, m->y + 0.5f + mob_rand() * mob_defs[m->kind].height, m->z + (mob_rand() * 2.0f - 1.0f) * 0.4f);
		} else {
			return 1; /* it will not eat now, and the young never do, but the click is still on the animal */
		}
		if (survival_active) consume_hand_item();
		return 1;
	}
	if (m->kind == MOB_PIG && m->saddled) {
		mob_mount(index);
		return 1;
	}
	if (m->kind == MOB_PIG && !mobs_is_baby(m) && hand_item() == ITEM_SADDLE) {
		m->saddled = 1;
		mob_say(m, SOUND_MOB_SPECIAL); /* mob.horse.leather */
		if (survival_active) consume_hand_item();
		return 1;
	}
	if (m->kind == MOB_CREEPER && hand_item() == ITEM_FLINT_AND_STEEL) {
		/* EntityCreeper.interact */
		m->ignited = 1;
		sound_play_ignite();
		hand_item_damage(1);
		return 1;
	}
	if (m->kind == MOB_SHEEP && !m->sheared && !mobs_is_baby(m) && hand_item() == ITEM_SHEARS) {
		/* EntitySheep.interact: one to three wool of its colour, and the fleece is gone until it grazes. */
		m->sheared = 1;
		mob_say(m, SOUND_MOB_SPECIAL); /* mob.sheep.shear */
		hand_item_damage(1);
		{
			ItemStack wool;
			int n = 1 + mob_rand_int(3);
			memset(&wool, 0, sizeof wool);
			wool.item = (u16)(BLOCK_WHITE_WOOL + m->color);
			wool.count = 1;
			while (n--) spawn_entity_flung(m->x, m->y + 1.0f, m->z, &wool, (mob_rand() - mob_rand()) * 0.1f, 0.2f + mob_rand() * 0.05f, (mob_rand() - mob_rand()) * 0.1f);
		}
		return 1;
	}
	if (m->kind == MOB_ZOMBIE && m->variant == 1 && hand_item() == ITEM_GOLDEN_APPLE && m->weak_time > 0.0f && m->cure_time <= 0.0f) {
		/* EntityZombie.interact: a weakened zombie villager fed a golden apple is a villager again in three to five minutes */
		if (survival_active) consume_hand_item();
		m->cure_time = 3600.0f + (f32)mob_rand_int(2401);
		m->weak_time = 0.0f;
		mobs_effect((int)(m - mobs), FX_STRENGTH, (int)m->cure_time, 0);
		mob_say(m, SOUND_MOB_SPECIAL);
		return 1;
	}
	if (m->kind == MOB_MUSHROOM_COW && !mobs_is_baby(m) && hand_item() == ITEM_BOWL) {
		/* EntityMooshroom.interact: a bowl comes back full of stew */
		if (inventory[hotbar_selection].count > 1) {
			if (!inventory_give(ITEM_MUSHROOM_STEW, 1) && survival_active) consume_hand_item();
		} else {
			inventory[hotbar_selection].item = ITEM_MUSHROOM_STEW;
			selected_block = hand_block();
		}
		return 1;
	}
	if (m->kind == MOB_MUSHROOM_COW && !mobs_is_baby(m) && hand_item() == ITEM_SHEARS) {
		/* shorn, it is an ordinary cow and leaves five red mushrooms */
		mob_say(m, SOUND_MOB_SPECIAL); /* mob.sheep.shear */
		m->kind = MOB_COW;
		blast_effect(m->x, m->y + mob_box_height(m) * 0.5f, m->z, 1.0f); /* largeexplode */
		hand_item_damage(1);
		spawn_entity_item(m->x, m->y + 1.3f, m->z, BLOCK_RED_MUSHROOM, 5);
		return 1;
	}
	if ((m->kind == MOB_COW || m->kind == MOB_MUSHROOM_COW) && survival_active && hand_item() == ITEM_BUCKET) {
		/* EntityCow.interact: an empty bucket becomes a bucket of milk, but not in creative */
		if (inventory[hotbar_selection].count > 1) {
			consume_hand_item();
			if (inventory_give(ITEM_MILK_BUCKET, 1)) spawn_entity_item(m->x, m->y + 0.8f, m->z, ITEM_MILK_BUCKET, 1);
		} else {
			inventory[hotbar_selection].item = ITEM_MILK_BUCKET;
			selected_block = hand_block();
		}
		return 1;
	}
	dye = mob_dye_colour(hand_item());
	if (m->kind == MOB_SHEEP && !m->sheared && dye >= 0) {
		if (m->color != dye) {
			m->color = (u8)dye;
			if (survival_active) consume_hand_item();
		}
		return 1;
	}
	return 0;
}

/* Whether what mobs_use_view would do to the mob in view goes on while the button stays down: feeding, shearing, dyeing, milking and taming, but nothing that a second use would undo. */
int mobs_use_repeats(void)
{
	const int index = mob_under_crosshair(), item = hand_item();
	const Mob *m;
	if (index < 0 || !inventory[hotbar_selection].count) return 0;
	m = &mobs[index];
	if (m->leash == LEASH_PLAYER) return 0;
	if (m->kind == MOB_WOLF) return m->tame ? mob_wolf_meat(item) && m->health < 20.0f : item == ITEM_BONE && m->anger <= 0.0f;
	if (m->kind == MOB_OCELOT) return !m->tame && mob_fish(item);
	if (m->kind == MOB_SHEEP && !m->sheared && ((item == ITEM_SHEARS && !mobs_is_baby(m)) || (mob_dye_colour(item) >= 0 && mob_dye_colour(item) != m->color))) return 1;
	if ((m->kind == MOB_COW || m->kind == MOB_MUSHROOM_COW) && ((item == ITEM_BUCKET && survival_active) || (item == ITEM_BOWL && m->kind == MOB_MUSHROOM_COW && !mobs_is_baby(m)))) return 1;
	return m->kind != MOB_HORSE && !m->saddled && mob_breedable(m->kind) && mob_can_love(m) && m->grow_age == 0.0f && m->love <= 0.0f && mob_breeding_item(m->kind, item);
}

int mobs_in_view(void)
{
	return mob_under_crosshair() >= 0;
}

/* EntityCrit2FX: for three ticks a body that took a critical or an enchanted blow throws stars from sixteen points of a ball about it. */
static struct { s16 mob; u8 magic; f32 left, owed; } crit_bursts[4];

static void mob_crit_burst(int mob, int magic)
{
	int i, pick = 0;
	for (i = 0; i < 4; ++i)
		if (crit_bursts[i].left < crit_bursts[pick].left) pick = i;
	crit_bursts[pick].mob = (s16)mob;
	crit_bursts[pick].magic = (u8)magic;
	crit_bursts[pick].left = 3.0f;
	crit_bursts[pick].owed = 1.0f;
}

static void crit_bursts_update(f32 ticks)
{
	int i, k;
	for (i = 0; i < 4; ++i) {
		const Mob *m = &mobs[crit_bursts[i].mob];
		if (crit_bursts[i].left <= 0.0f) continue;
		if (!m->active) { crit_bursts[i].left = 0.0f; continue; }
		for (crit_bursts[i].owed += ticks; crit_bursts[i].owed >= 1.0f && crit_bursts[i].left > 0.0f; crit_bursts[i].owed -= 1.0f, crit_bursts[i].left -= 1.0f)
			for (k = 0; k < 16; ++k) {
				f32 a = mob_rand() * 2.0f - 1.0f, b = mob_rand() * 2.0f - 1.0f, c = mob_rand() * 2.0f - 1.0f, half = mob_half_width(m) * 0.5f, tall = mob_box_height(m);
				if (a * a + b * b + c * c > 1.0f) continue;
				spawn_crit(m->x + a * half, m->y + tall * 0.5f + b * tall * 0.25f, m->z + c * half, a, b + 0.2f, c, crit_bursts[i].magic);
			}
	}
}

int mobs_attack_view(void)
{
	int best = mob_under_crosshair();
	if (!spectator_mode) {
		f32 origin[3] = { player_x, player_y, player_z }, dir[3] = { sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch) };
		if (projectile_deflect(origin, dir, MOB_REACH)) return 1;
	}
	if (best < 0) return 0;
	{
		/* EntityPlayer.attackTargetEntityWithCurrentItem: the held tool's damage, half again when the blow lands while falling. */
		f32 damage = mob_held_damage(), magic = 0.0f;
		int tool = item_def(hand_item())->tool, knock = held_ench(EN_KNOCKBACK), fire = held_ench(EN_FIRE_ASPECT);
		int kind = mobs[best].kind, looting = held_ench(EN_LOOTING);
		/* it takes a fall in the open: not in water, on a ladder, blind or in the saddle */
		int crit = velocity_y < 0.0f && !player_flying && ridden_mob < 0 && player_can_crit() && effect_amp(FX_BLIND) < 0;
		/* EnchantmentDamage: Sharpness on anything, Smite on the undead, Bane of Arthropods on spiders and silverfish */
		magic += 1.25f * (f32)held_ench(EN_SHARPNESS);
		if (kind == MOB_ZOMBIE || kind == MOB_SKELETON || kind == MOB_PIGZOMBIE || kind == MOB_WITHER) magic += 2.5f * (f32)held_ench(EN_SMITE);
		if (kind == MOB_SPIDER || kind == MOB_CAVE_SPIDER || kind == MOB_SILVERFISH) magic += 2.5f * (f32)held_ench(EN_BANE);
		mobs[best].looting = (u8)looting;
		mobs_pets_attack(&mobs[best]);
		if (tool == TOOL_SWORD) hand_item_damage(1); /* ItemSword.hitEntity costs 1, the other tools 2 */
		else if (tool) hand_item_damage(2);
		if (crit) damage *= MOB_CRIT_SCALE;
		if (fire && mobs[best].burn <= 0.0f) mobs_ignite(best, 80.0f * (f32)fire);
		if (mob_hurt_from(&mobs[best], damage + magic, player_x, player_z, 1, 1)) {
			if (survival_active) exhaustion += 0.3f; /* EntityPlayer.attackTargetEntityWithCurrentItem */
			if (damage + magic >= 18.0f) achievement_unlock(ACH_OVERKILL);
			if (crit) mob_crit_burst(best, 0);
			if (magic > 0.0f) mob_crit_burst(best, 1);
			/* each level of Knockback, and sprinting as one more: half a block a tick along the player's heading and a little up; a sprinting player slows to 0.6 and stops sprinting */
			if (player_sprinting()) { ++knock; player_stop_sprint(); }
			if (knock) mobs_push(best, sinf(yaw) * 0.5f * (f32)knock, 0.1f, cosf(yaw) * 0.5f * (f32)knock);
		}
	}
	return 1;
}

void mobs_hurt_cell(int x, int y, int z, f32 amount)
{
	int i;
	for (i = 0; i < MOB_MAX; ++i) {
		Mob *m = &mobs[i];
		if (m->active && fabsf(m->x - (x + 0.5f)) < 0.8f && fabsf(m->z - (z + 0.5f)) < 0.8f && m->y < y + 1.0f && m->y + mob_box_height(m) > y - 1.0f) mob_hurt(m, amount);
	}
}

int mobs_monster_near(int x, int y, int z)
{
	int i;
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *m = &mobs[i];
		f32 near = 8.0f + mob_half_width(m); /* EntityMob only, within eight blocks of the head and five up or down */
		if (m->active && !m->dying && mob_is_monster(m->kind) && m->kind != MOB_SLIME && m->kind != MOB_MAGMA_CUBE && m->kind != MOB_GHAST && fabsf(m->x - (f32)x) < near && m->y < (f32)y + 5.0f && m->y + mob_box_height(m) > (f32)y - 5.0f && fabsf(m->z - (f32)z) < near) return 1;
	}
	return 0;
}

/* EntityCreeper.onDeath: a creeper that a skeleton's arrow kills leaves one of the twelve music discs. */
void mobs_shot_by_mob(int index, int shooter)
{
	Mob *m = &mobs[index];
	if (!m->dying && shooter >= 0 && shooter < MOB_MAX && shooter != index && mobs[shooter].active && !mobs[shooter].dying && mob_brawls(m->kind)) mob_set_prey(m, &mobs[shooter]);
	if (survival_active && m->kind == MOB_CREEPER && m->dying && shooter >= 0 && shooter < MOB_MAX && mobs[shooter].kind == MOB_SKELETON)
		mob_drop(m, ITEM_RECORD_11 + mob_rand_int(ITEM_RECORD_WARD - ITEM_RECORD_11 + 1), 1);
}

void mobs_arrow_landed(int index)
{
	const Mob *m = &mobs[index];
	if (m->kind == MOB_SKELETON && m->dying && (m->x - player_x) * (m->x - player_x) + (m->z - player_z) * (m->z - player_z) >= 2500.0f) achievement_unlock(ACH_SNIPE);
}

int mobs_horse_gear(int index, int *saddle, int *armour)
{
	const Mob *m;
	f32 dx, dz;
	if (index < 0 || index >= MOB_MAX) return 0;
	m = &mobs[index];
	dx = m->x - player_x;
	dz = m->z - player_z;
	if (!m->active || m->dying || m->kind != MOB_HORSE || !m->tame || dx * dx + dz * dz > 64.0f) return 0;
	*saddle = m->saddled ? ITEM_SADDLE : 0;
	*armour = m->horse_armour ? horse_armour_items[(m->horse_armour - 1) % 3] : 0;
	return 1;
}

void mobs_horse_set_gear(int index, int saddle, int armour)
{
	Mob *m = &mobs[index];
	u8 had = m->horse_armour;
	int i;
	if (saddle == ITEM_SADDLE && !m->saddled) mob_say(m, SOUND_MOB_SPECIAL); /* mob.horse.leather */
	m->saddled = saddle == ITEM_SADDLE;
	m->horse_armour = 0;
	for (i = 0; i < 3; ++i)
		if (armour == horse_armour_items[i]) m->horse_armour = (u8)(i + 1);
	if (m->horse_armour && m->horse_armour != had) mob_say(m, SOUND_MOB_SPECIAL_BIG); /* mob.horse.armor */
}

/* A villager keeps its number in the colour and marking it has no other use for, which are saved with it. */
int mobs_trader(int index, int *profession)
{
	Mob *m;
	int id, tries;
	if (index < 0 || index >= MOB_MAX || !mobs[index].active || mobs[index].kind != MOB_VILLAGER) return 0;
	m = &mobs[index];
	*profession = m->variant % 5;
	id = m->color | m->marking << 8;
	for (tries = 0; !id && tries < 8; ++tries) id = rand() & 0xFFFF;
	m->color = (u8)id;
	m->marking = (u8)(id >> 8);
	return id;
}
