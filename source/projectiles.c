#include <math.h>
#include <string.h>
#include "achievements.h"
#include "menu.h"
#include "boats.h"
#include "carts.h"
#include "relics.h"
#include "ambience.h"
#include "farming.h"
#include "projectiles.h"
#include "structures.h"
#include "brewing.h"
#include "effects.h"
#include "survival.h"
#include "enchant.h"
#include "blast.h"
#include "blocks.h"
#include "flat_item.h"
#include "gameplay.h"
#include "hand.h"
#include "items.h"
#include "lighting.h"
#include "mesh.h"
#include "mobs.h"
#include "particles.h"
#include "sound.h"
#include "state.h"
#include "world.h"
#include "world_edit.h"

#define PROJ_GRAVITY 0.03f /* snowball, blocks per tick per tick */
#define PROJ_AIR_DRAG 0.99f /* snowball share of speed kept per tick */
#define PROJ_WATER_DRAG 0.8f
#define PROJ_FIREBALL_DRAG 0.95f /* EntityFireball.getMotionFactor */
#define PROJ_FIREBALL_PUSH 0.1f /* length of the acceleration vector */
#define PROJ_HIT_MARGIN 0.3f /* blocks the target box grows */
#define PROJ_IGNORE_SHOOTER 25.0f /* ticks a fireball cannot hit its shooter */
#define PROJ_LIFE 600.0f /* ticks before an unspent projectile is dropped */
#define PROJ_STEP 0.125f /* blocks between block samples along a move */
#define PROJ_LARGE_DAMAGE 6.0f
#define PROJ_SMALL_DAMAGE 5.0f
#define PROJ_SNOWBALL_BLAZE_DAMAGE 3.0f
#define PROJ_POTION_GRAVITY 0.05f /* EntityPotion.getGravityVelocity */
#define PROJ_POTION_RADIUS 4.0f /* splash reach, blocks */
#define PROJ_POTION_DAMAGE 6.0f /* instant damage at the point of impact */
#define PROJ_DEG 57.295776f
#define PROJ_THROW_SPEED 1.5f /* EntityThrowable.func_70182_d */
#define PROJ_XP_SPEED 0.7f
#define PROJ_XP_GRAVITY 0.07f
#define PROJ_XP_LIFT 0.3490659f /* EntityExpBottle aims 20 degrees above the look */
#define PROJ_PEARL_DAMAGE 5.0f

Projectile projectiles[PROJECTILE_MAX];
static u32 proj_seed = 0x2545F491u;

static u32 proj_next(void)
{
	proj_seed ^= proj_seed << 13;
	proj_seed ^= proj_seed >> 17;
	proj_seed ^= proj_seed << 5;
	return proj_seed;
}

static f32 proj_rand(void)
{
	return (f32)(proj_next() >> 8) * (1.0f / 16777216.0f);
}

/* Box-Muller, like Random.nextGaussian. */
static f32 proj_gauss(void)
{
	f32 u = proj_rand(), v = proj_rand();
	if (u < 1.0e-6f) u = 1.0e-6f;
	return sqrtf(-2.0f * logf(u)) * cosf(6.2831855f * v);
}

void projectiles_reset(void)
{
	memset(projectiles, 0, sizeof(projectiles));
}

static Projectile *proj_alloc(void)
{
	int i;
	for (i = 0; i < PROJECTILE_MAX; ++i) {
		if (!projectiles[i].active) {
			memset(&projectiles[i], 0, sizeof(Projectile));
			projectiles[i].active = 1;
			return &projectiles[i];
		}
	}
	return NULL;
}

/* EntityFireball.attackEntityFrom: it takes the line of the player's look, and is theirs from then on. */
static int deflect_along(const f32 origin[3], const f32 dir[3], f32 reach, const f32 heading[3], f32 width)
{
	int i;
	for (i = 0; i < PROJECTILE_MAX; ++i) {
		Projectile *p = &projectiles[i];
		f32 dx, dy, dz, along;
		if (!p->active || p->kind != PROJ_LARGE_FIREBALL) continue;
		dx = p->x - origin[0]; dy = p->y - origin[1]; dz = p->z - origin[2];
		along = dx * dir[0] + dy * dir[1] + dz * dir[2];
		if (along < 0.0f || along > reach || dx * dx + dy * dy + dz * dz - along * along > width * width) continue;
		p->vx = heading[0]; p->vy = heading[1]; p->vz = heading[2];
		p->ax = heading[0] * PROJ_FIREBALL_PUSH; p->ay = heading[1] * PROJ_FIREBALL_PUSH; p->az = heading[2] * PROJ_FIREBALL_PUSH;
		p->shooter = PROJECTILE_NO_SHOOTER;
		p->deflected = 1;
		p->age = 0.0f;
		return 1;
	}
	return 0;
}

int projectile_deflect(const f32 origin[3], const f32 dir[3], f32 reach)
{
	return deflect_along(origin, dir, reach, dir, 1.5f);
}

/* An arrow or anything thrown that the player sent into a ghast's fireball turns it the way the player looks. */
int projectile_deflect_path(const f32 a[3], const f32 b[3])
{
	f32 look[3] = { sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch) };
	f32 dir[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
	f32 len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	if (len < 1.0e-4f) return 0;
	dir[0] /= len; dir[1] /= len; dir[2] /= len;
	return deflect_along(a, dir, len, look, 0.8f);
}

Projectile *projectile_fireball(int kind, int shooter, f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz)
{
	Projectile *p = proj_alloc();
	f32 len;
	if (!p) return NULL;
	dx += proj_gauss() * 0.4f;
	dy += proj_gauss() * 0.4f;
	dz += proj_gauss() * 0.4f;
	len = sqrtf(dx * dx + dy * dy + dz * dz);
	if (len < 1.0e-4f) len = 1.0e-4f;
	p->kind = (u8)kind;
	p->shooter = (s16)shooter;
	p->x = x;
	p->y = y;
	p->z = z;
	p->ax = dx / len * PROJ_FIREBALL_PUSH;
	p->ay = dy / len * PROJ_FIREBALL_PUSH;
	p->az = dz / len * PROJ_FIREBALL_PUSH;
	return p;
}

Projectile *projectile_throw(int shooter, f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz, f32 speed, f32 inaccuracy)
{
	Projectile *p = proj_alloc();
	f32 len = sqrtf(dx * dx + dy * dy + dz * dz);
	if (!p) return NULL;
	if (len < 1.0e-4f) len = 1.0e-4f;
	dx = dx / len + proj_gauss() * 0.0075f * inaccuracy;
	dy = dy / len + proj_gauss() * 0.0075f * inaccuracy;
	dz = dz / len + proj_gauss() * 0.0075f * inaccuracy;
	p->kind = PROJ_SNOWBALL;
	p->shooter = (s16)shooter;
	p->x = x;
	p->y = y;
	p->z = z;
	p->vx = dx * speed;
	p->vy = dy * speed;
	p->vz = dz * speed;
	return p;
}

void projectile_potion(int shooter, int potion, f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz)
{
	Projectile *p = proj_alloc();
	f32 len = sqrtf(dx * dx + dy * dy + dz * dz);
	if (!p) return;
	if (len < 1.0e-4f) len = 1.0e-4f;
	dx = dx / len + proj_gauss() * 0.0075f * 8.0f;
	dy = dy / len + proj_gauss() * 0.0075f * 8.0f;
	dz = dz / len + proj_gauss() * 0.0075f * 8.0f;
	p->kind = PROJ_POTION;
	p->potion = (u8)potion;
	p->shooter = (s16)shooter;
	p->x = x;
	p->y = y;
	p->z = z;
	p->vx = dx * 0.75f;
	p->vy = dy * 0.75f;
	p->vz = dz * 0.75f;
}

/* Snowballs, eggs, pearls and bottles all fly as EntityThrowable does. */
static int proj_thrown(int kind)
{
	return kind == PROJ_SNOWBALL || kind == PROJ_EGG || kind == PROJ_PEARL || kind == PROJ_XP_BOTTLE;
}

static int proj_item(int kind)
{
	switch (kind) {
	case PROJ_SNOWBALL: return ITEM_SNOWBALL;
	case PROJ_EGG: return ITEM_EGG;
	case PROJ_WITHER_SKULL: return ITEM_SKULL_WITHER;
	case PROJ_PEARL: return ITEM_ENDER_PEARL;
	case PROJ_XP_BOTTLE: return ITEM_EXPERIENCE_BOTTLE;
	case PROJ_POTION: return ITEM_SPLASH_POTION;
	case PROJ_EYE: return ITEM_ENDER_EYE;
	default: return ITEM_FIRE_CHARGE;
	}
}

/* ItemSnowball, ItemEgg, ItemEnderPearl and ItemExpBottle onItemRightClick: the throw leaves beside the right hand, a little below the eye, with a bow twang. */
int projectile_use(int item)
{
	int kind = item == ITEM_SNOWBALL ? PROJ_SNOWBALL : item == ITEM_EGG ? PROJ_EGG : item == ITEM_ENDER_PEARL ? PROJ_PEARL : item == ITEM_EXPERIENCE_BOTTLE ? PROJ_XP_BOTTLE : item == ITEM_SPLASH_POTION ? PROJ_POTION : -1;
	f32 aim, x, y, z;
	Projectile *p;
	if (item == ITEM_ENDER_EYE && !has_sky()) return 1; /* no stronghold to be found here: it stays in the hand */
	if (item == ITEM_ENDER_EYE) {
		/* EntityEnderEye.moveTowards: up and twelve blocks on toward a stronghold that is farther than that */
		f32 tx = 0.0f, ty = 0.0f, tz = 0.0f, dx, dz, dist;
		p = projectile_throw(PROJECTILE_NO_SHOOTER, player_x, player_y - 0.12f, player_z, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f);
		if (!p) return 1;
		structures_nearest_stronghold(player_x, player_z, &tx, &ty, &tz);
		dx = tx - p->x;
		dz = tz - p->z;
		dist = sqrtf(dx * dx + dz * dz);
		p->kind = PROJ_EYE;
		p->ax = dist > 12.0f ? p->x + dx / dist * 12.0f : tx;
		p->az = dist > 12.0f ? p->z + dz / dist * 12.0f : tz;
		p->ay = dist > 12.0f ? p->y + 8.0f : ty;
		p->potion = proj_rand() < 0.8f; /* four in five come down again */
		sound_play_bow(0.4f / (proj_rand() * 0.4f + 0.8f));
		hand_swing();
		if (survival_active) consume_hand_item();
		return 1;
	}
	if (kind < 0) return 0; /* 1.7.10 keeps pearls from creative players; here they work for them too, as they have since 1.9 */
	aim = kind == PROJ_XP_BOTTLE || kind == PROJ_POTION ? pitch + PROJ_XP_LIFT : pitch;
	x = player_x - cosf(yaw) * 0.16f;
	y = player_y - 0.1f;
	z = player_z + sinf(yaw) * 0.16f;
	p = projectile_throw(PROJECTILE_NO_SHOOTER, x, y, z, sinf(yaw) * cosf(pitch), sinf(aim), cosf(yaw) * cosf(pitch), kind == PROJ_XP_BOTTLE ? PROJ_XP_SPEED : kind == PROJ_POTION ? 0.5f : PROJ_THROW_SPEED, 1.0f);
	if (!p) return 1;
	p->kind = (u8)kind;
	p->potion = inventory[hotbar_selection].wear;
	sound_play_bow(0.4f / (proj_rand() * 0.4f + 0.8f));
	hand_swing();
	if (survival_active) consume_hand_item();
	return 1;
}

/* What is seen and heard where a thrown item breaks: a bottle shatters into swirls of its colour, a pearl leaves motes of portal, and snowballs and eggs both crumble to snow. */
static void proj_burst(const Projectile *p)
{
	int i, fx, ticks, amp;
	if (p->kind == PROJ_POTION || p->kind == PROJ_XP_BOTTLE) {
		const int potion = p->kind == PROJ_POTION ? p->potion : 0;
		const int instant = potion_effect(potion, &fx, &ticks, &amp) && (fx == FX_HEAL || fx == FX_HARM);
		spawn_potion_splash(p->x, p->y, p->z, potion_color(potion), instant);
		sound_play_smash_at(p->x, p->y, p->z);
	} else if (p->kind == PROJ_PEARL) {
		for (i = 0; i < 32; ++i) spawn_portal(p->x, p->y + proj_rand() * 2.0f, p->z, proj_gauss(), 0.0f, proj_gauss());
	} else if (p->kind == PROJ_EYE) {
		/* level event 2003: shards, and two rings of motes drawn in from five and seven blocks round */
		const f32 x = floorf(p->x) + 0.5f, y = floorf(p->y), z = floorf(p->z) + 0.5f;
		for (i = 0; i < 8; ++i) spawn_item_crack(ITEM_ENDER_EYE, x, y, z, proj_gauss() * 0.15f, proj_rand() * 0.2f, proj_gauss() * 0.15f);
		for (i = 0; i < 40; ++i) {
			const f32 c = cosf((f32)i * 0.15707963f), s = sinf((f32)i * 0.15707963f);
			spawn_portal(x + c * 5.0f, y - 0.4f, z + s * 5.0f, c * -5.0f, 0.0f, s * -5.0f);
			spawn_portal(x + c * 5.0f, y - 0.4f, z + s * 5.0f, c * -7.0f, 0.0f, s * -7.0f);
		}
	} else {
		for (i = 0; i < 8; ++i) spawn_item_crack(ITEM_SNOWBALL, p->x, p->y, p->z, 0.0f, 0.0f, 0.0f);
	}
}

/* World.rayTraceBlocks as EntityThrowable and EntityFireball call it: anything that can be pointed at stops them, plants too. */
static int proj_blocked(f32 x, f32 y, f32 z)
{
	const int bx = floor_to_int(x), by = floor_to_int(y), bz = floor_to_int(z), block = block_at(bx, by, bz);
	if (block == BLOCK_AIR || is_fluid(block) || block == BLOCK_FIRE) return 0;
	if (is_solid(block)) return 1;
	if (is_model(block) && (block_def(block)->flags & BF_COLLIDE)) return block_model_hits(bx, by, bz, x, y - 0.02f, z, 0.02f, 0.04f);
	if (is_collidable(block)) return 1;
	if (is_plant(block) || is_cross(block)) return y - (f32)by < 0.8f && fabsf(x - (f32)bx - 0.5f) < 0.4f && fabsf(z - (f32)bz - 0.5f) < 0.4f;
	return 0;
}

/* Resistance of a block to an explosion. Vanilla values run about five times the hardness, and fluids hold at 100. */
/* Block.getExplosionResistance: a block's hardness, unless the game gives it a resistance of its own (setResistance, of which three fifths count). */
static f32 block_blast_resistance(int block)
{
	const BlockDef *def = block_def(block);
	if (is_fluid(block)) return 100.0f;
	if (def->hardness < 0.0f) return 3600000.0f;
	switch (block) {
	case BLOCK_STONE: case BLOCK_COBBLESTONE: case BLOCK_GOLD_BLOCK: case BLOCK_IRON_BLOCK: case BLOCK_BRICKS:
	case BLOCK_MOSSY_COBBLESTONE: case BLOCK_DIAMOND_BLOCK: case BLOCK_JUKEBOX: case BLOCK_STONEBRICK: case BLOCK_MOSSY_STONEBRICK:
	case BLOCK_CRACKED_STONEBRICK: case BLOCK_CARVED_STONEBRICK: case BLOCK_NETHER_BRICK: case BLOCK_EMERALD_BLOCK: case BLOCK_REDSTONE_BLOCK:
	case BLOCK_COAL_BLOCK: case BLOCK_STONE_SLAB: case BLOCK_STONE_SLAB_TOP: case BLOCK_COBBLE_SLAB: case BLOCK_COBBLE_SLAB_TOP:
	case BLOCK_SANDSTONE_SLAB: case BLOCK_SANDSTONE_SLAB_TOP: case BLOCK_BRICK_SLAB: case BLOCK_BRICK_SLAB_TOP: case BLOCK_COBBLE_STAIRS:
	case BLOCK_COBBLE_STAIRS_WEST_TOP: case BLOCK_COBBLE_STAIRS_EAST: case BLOCK_COBBLE_STAIRS_EAST_TOP: case BLOCK_COBBLE_STAIRS_NORTH: case BLOCK_COBBLE_STAIRS_NORTH_TOP:
	case BLOCK_COBBLE_STAIRS_SOUTH: case BLOCK_COBBLE_STAIRS_SOUTH_TOP: case BLOCK_BRICK_STAIRS: case BLOCK_BRICK_STAIRS_WEST_TOP: case BLOCK_BRICK_STAIRS_EAST:
	case BLOCK_BRICK_STAIRS_EAST_TOP: case BLOCK_BRICK_STAIRS_NORTH: case BLOCK_BRICK_STAIRS_NORTH_TOP: case BLOCK_BRICK_STAIRS_SOUTH: case BLOCK_BRICK_STAIRS_SOUTH_TOP:
	case BLOCK_STONE_BRICK_STAIRS: case BLOCK_STONE_BRICK_STAIRS_WEST_TOP: case BLOCK_STONE_BRICK_STAIRS_EAST: case BLOCK_STONE_BRICK_STAIRS_EAST_TOP: case BLOCK_STONE_BRICK_STAIRS_NORTH:
	case BLOCK_STONE_BRICK_STAIRS_NORTH_TOP: case BLOCK_STONE_BRICK_STAIRS_SOUTH: case BLOCK_STONE_BRICK_STAIRS_SOUTH_TOP: case BLOCK_NETHER_BRICK_STAIRS: case BLOCK_NETHER_BRICK_STAIRS_WEST_TOP:
	case BLOCK_NETHER_BRICK_STAIRS_EAST: case BLOCK_NETHER_BRICK_STAIRS_EAST_TOP: case BLOCK_NETHER_BRICK_STAIRS_NORTH: case BLOCK_NETHER_BRICK_STAIRS_NORTH_TOP: case BLOCK_NETHER_BRICK_STAIRS_SOUTH:
	case BLOCK_NETHER_BRICK_STAIRS_SOUTH_TOP: case BLOCK_STONE_BRICK_SLAB: case BLOCK_STONE_BRICK_SLAB_TOP: case BLOCK_NETHER_BRICK_SLAB: case BLOCK_NETHER_BRICK_SLAB_TOP:
	case BLOCK_QUARTZ_SLAB: case BLOCK_QUARTZ_SLAB_TOP: case BLOCK_NETHER_BRICK_FENCE: case BLOCK_COBBLE_WALL: case BLOCK_MOSSY_COBBLE_WALL:
	case BLOCK_IRON_BARS:
		return 6.0f;
	case BLOCK_COAL_ORE: case BLOCK_IRON_ORE: case BLOCK_GOLD_ORE: case BLOCK_DIAMOND_ORE: case BLOCK_REDSTONE_ORE: case BLOCK_REDSTONE_ORE_LIT:
	case BLOCK_LAPIS_ORE: case BLOCK_OAK_PLANKS: case BLOCK_SPRUCE_PLANKS: case BLOCK_BIRCH_PLANKS: case BLOCK_JUNGLE_PLANKS:
	case BLOCK_ACACIA_PLANKS: case BLOCK_DARK_OAK_PLANKS: case BLOCK_LAPIS_BLOCK: case BLOCK_EMERALD_ORE: case BLOCK_QUARTZ_ORE:
	case BLOCK_OAK_SLAB: case BLOCK_OAK_SLAB_TOP: case BLOCK_SPRUCE_SLAB: case BLOCK_SPRUCE_SLAB_TOP: case BLOCK_BIRCH_SLAB:
	case BLOCK_BIRCH_SLAB_TOP: case BLOCK_JUNGLE_SLAB: case BLOCK_JUNGLE_SLAB_TOP: case BLOCK_ACACIA_SLAB: case BLOCK_ACACIA_SLAB_TOP:
	case BLOCK_DARK_OAK_SLAB: case BLOCK_DARK_OAK_SLAB_TOP: case BLOCK_OAK_STAIRS: case BLOCK_OAK_STAIRS_WEST_TOP: case BLOCK_OAK_STAIRS_EAST:
	case BLOCK_OAK_STAIRS_EAST_TOP: case BLOCK_OAK_STAIRS_NORTH: case BLOCK_OAK_STAIRS_NORTH_TOP: case BLOCK_OAK_STAIRS_SOUTH: case BLOCK_OAK_STAIRS_SOUTH_TOP:
	case BLOCK_OAK_FENCE: case BLOCK_FENCE_GATE: case BLOCK_SPRUCE_STAIRS: case BLOCK_SPRUCE_STAIRS_WEST_TOP: case BLOCK_SPRUCE_STAIRS_EAST:
	case BLOCK_SPRUCE_STAIRS_EAST_TOP: case BLOCK_SPRUCE_STAIRS_NORTH: case BLOCK_SPRUCE_STAIRS_NORTH_TOP: case BLOCK_SPRUCE_STAIRS_SOUTH: case BLOCK_SPRUCE_STAIRS_SOUTH_TOP:
	case BLOCK_BIRCH_STAIRS: case BLOCK_BIRCH_STAIRS_WEST_TOP: case BLOCK_BIRCH_STAIRS_EAST: case BLOCK_BIRCH_STAIRS_EAST_TOP: case BLOCK_BIRCH_STAIRS_NORTH:
	case BLOCK_BIRCH_STAIRS_NORTH_TOP: case BLOCK_BIRCH_STAIRS_SOUTH: case BLOCK_BIRCH_STAIRS_SOUTH_TOP: case BLOCK_JUNGLE_STAIRS: case BLOCK_JUNGLE_STAIRS_WEST_TOP:
	case BLOCK_JUNGLE_STAIRS_EAST: case BLOCK_JUNGLE_STAIRS_EAST_TOP: case BLOCK_JUNGLE_STAIRS_NORTH: case BLOCK_JUNGLE_STAIRS_NORTH_TOP: case BLOCK_JUNGLE_STAIRS_SOUTH:
	case BLOCK_JUNGLE_STAIRS_SOUTH_TOP: case BLOCK_ACACIA_STAIRS: case BLOCK_ACACIA_STAIRS_WEST_TOP: case BLOCK_ACACIA_STAIRS_EAST: case BLOCK_ACACIA_STAIRS_EAST_TOP:
	case BLOCK_ACACIA_STAIRS_NORTH: case BLOCK_ACACIA_STAIRS_NORTH_TOP: case BLOCK_ACACIA_STAIRS_SOUTH: case BLOCK_ACACIA_STAIRS_SOUTH_TOP: case BLOCK_DARK_OAK_STAIRS:
	case BLOCK_DARK_OAK_STAIRS_WEST_TOP: case BLOCK_DARK_OAK_STAIRS_EAST: case BLOCK_DARK_OAK_STAIRS_EAST_TOP: case BLOCK_DARK_OAK_STAIRS_NORTH: case BLOCK_DARK_OAK_STAIRS_NORTH_TOP:
	case BLOCK_DARK_OAK_STAIRS_SOUTH: case BLOCK_DARK_OAK_STAIRS_SOUTH_TOP: case BLOCK_COCOA:
		return 3.0f;
	case BLOCK_END_STONE: case BLOCK_DRAGON_EGG:
		return 9.0f;
	case BLOCK_OBSIDIAN: case BLOCK_ANVIL: case BLOCK_ENCHANTING_TABLE: case BLOCK_ANVIL_X:
		return 1200.0f;
	case BLOCK_ENDER_CHEST:
		return 600.0f;
	case BLOCK_HOPPER:
		return 4.8f;
	case BLOCK_TERRACOTTA: case BLOCK_WHITE_CLAY: case BLOCK_ORANGE_CLAY: case BLOCK_MAGENTA_CLAY: case BLOCK_LIGHT_BLUE_CLAY:
	case BLOCK_YELLOW_CLAY: case BLOCK_LIME_CLAY: case BLOCK_PINK_CLAY: case BLOCK_GRAY_CLAY: case BLOCK_SILVER_CLAY:
	case BLOCK_CYAN_CLAY: case BLOCK_PURPLE_CLAY: case BLOCK_BLUE_CLAY: case BLOCK_BROWN_CLAY: case BLOCK_GREEN_CLAY:
	case BLOCK_RED_CLAY: case BLOCK_BLACK_CLAY:
		return 4.2f;
	default: return def->hardness;
	}
}

/* True when no solid block lies between the explosion and a point, which halves nothing here: covered entities take no damage. */
static int blast_exposed(f32 x, f32 y, f32 z, f32 tx, f32 ty, f32 tz)
{
	f32 dx = tx - x, dy = ty - y, dz = tz - z;
	f32 len = sqrtf(dx * dx + dy * dy + dz * dz);
	int steps = (int)(len / 0.3f) + 1, i;
	for (i = 1; i < steps; ++i) {
		f32 t = (f32)i / (f32)steps;
		if (solid_at(floor_to_int(x + dx * t), floor_to_int(y + dy * t), floor_to_int(z + dz * t))) return 0;
	}
	return 1;
}

static int blast_by_mob, blast_flaming;
static void blast_things(f32 x, f32 y, f32 z, f32 radius);

/* World.getBlockDensity: the share of points on the box of a target that the blast centre sees along an unobstructed line. The grid is the vanilla one, a point every 1 / (2 * size + 1) of each side, capped at four a side. */
static f32 blast_density(f32 x, f32 y, f32 z, f32 cx, f32 feet, f32 cz, f32 hw, f32 h)
{
	int nx = (int)(hw * 4.0f + 1.0f) + 1, ny = (int)(h * 2.0f + 1.0f) + 1, ix, iy, iz, seen = 0;
	if (nx > 4) nx = 4;
	if (ny > 4) ny = 4;
	for (ix = 0; ix < nx; ++ix)
		for (iy = 0; iy < ny; ++iy)
			for (iz = 0; iz < nx; ++iz)
				if (blast_exposed(x, y, z, cx - hw + hw * 2.0f * ((f32)ix + 0.5f) / (f32)nx, feet + h * ((f32)iy + 0.5f) / (f32)ny, cz - hw + hw * 2.0f * ((f32)iz + 0.5f) / (f32)nx)) ++seen;
	return (f32)seen / (f32)(nx * ny * nx);
}

/* One living target of a blast (mob index, or -1 for the player), at its feet position. */
static void blast_hit_entity(f32 x, f32 y, f32 z, f32 radius, f32 ex, f32 feet, f32 ez, f32 hw, f32 h, f32 eye, int mob)
{
	f32 fx = ex - x, fy = feet - y, fz = ez - z, dist = sqrtf(fx * fx + fy * fy + fz * fz), dx, dy, dz, len, share, damage;
	if (dist > radius) return;
	dx = ex - x;
	dy = feet + eye - y;
	dz = ez - z;
	len = sqrtf(dx * dx + dy * dy + dz * dz);
	if (len < 0.0001f) return;
	share = (1.0f - dist / radius) * blast_density(x, y, z, ex, feet, ez, hw, h);
	/* behind cover it is still one point */
	damage = floorf((share * share + share) * 0.5f * 8.0f * radius + 1.0f);
	if (mob < 0) {
		damage_kind = DMG_BLAST;
		if (hurt_player(difficulty_scaled_damage(damage)) && blast_by_mob) player_knockback(x, z);
		player_push(dx / len * share, dy / len * share, dz / len * share);
	} else {
		mobs_hurt_blast(mob, damage, x, z, blast_by_mob); /* only a creeper's blast carries a knock; TNT has no attacker */
		mobs_push(mob, dx / len * share, dy / len * share, dz / len * share);
	}
}

/* Explosion.doExplosionB: one lost cell's share of the cloud, a white puff halfway out and smoke at the cell, faster the nearer the middle. */
static void blast_puff(int bx, int by, int bz, f32 x, f32 y, f32 z, f32 power)
{
	f32 px = bx + proj_rand(), py = by + proj_rand(), pz = bz + proj_rand();
	f32 ox = px - x, oy = py - y, oz = pz - z, len = sqrtf(ox * ox + oy * oy + oz * oz), speed;
	if (len < 0.001f) return;
	speed = 0.5f / (len / power + 0.1f) * (proj_rand() * proj_rand() + 0.3f) / len;
	ox *= speed;
	oy *= speed;
	oz *= speed;
	spawn_explode_puff((px + x) * 0.5f, (py + y) * 0.5f, (pz + z) * 0.5f, ox, oy, oz);
	spawn_smoke(px, py, pz, ox, oy, oz, 1.0f);
}

static f32 soft_cap; /* the most any block resists the running blast, 0 for no limit */

void explosion_soft_cap(f32 cap)
{
	soft_cap = cap;
}

void explosion(f32 x, f32 y, f32 z, f32 power)
{
	enum { RAYS = 16, REACH = 12, PUFFS = 64 };
	u32 lost[REACH * 2][REACH * 2]; /* the cells the rays got through, air too: a bit a cell along z */
	int cx = floor_to_int(x) - REACH, cy = floor_to_int(y) - REACH, cz = floor_to_int(z) - REACH;
	f32 radius = power * 2.0f;
	int i, j, k, cells = 0, stride, seen = 0;
	memset(lost, 0, sizeof lost);
	sound_play_explosion_at(x, y, z);
	blast_effect(x, y, z, power);
	/* Rays from the centre to the shell of a 16 cube; each loses strength per step and per block. Nothing breaks yet: walls still shield what stands behind them. */
	for (i = 0; i < RAYS; ++i) {
		for (j = 0; j < RAYS; ++j) {
			for (k = 0; k < RAYS; ++k) {
				f32 dx, dy, dz, len, intensity, px = x, py = y, pz = z;
				if (i != 0 && i != RAYS - 1 && j != 0 && j != RAYS - 1 && k != 0 && k != RAYS - 1) continue;
				dx = (f32)i / (RAYS - 1) * 2.0f - 1.0f;
				dy = (f32)j / (RAYS - 1) * 2.0f - 1.0f;
				dz = (f32)k / (RAYS - 1) * 2.0f - 1.0f;
				len = sqrtf(dx * dx + dy * dy + dz * dz);
				dx = dx / len * 0.3f;
				dy = dy / len * 0.3f;
				dz = dz / len * 0.3f;
				intensity = power * (0.7f + proj_rand() * 0.6f);
				while (intensity > 0.0f) {
					int bx = floor_to_int(px), by = floor_to_int(py), bz = floor_to_int(pz), block;
					if (by < 0 || by >= CHUNK_HEIGHT) break;
					block = block_at(bx, by, bz);
					if (block != BLOCK_AIR) {
						f32 resist = block_blast_resistance(block);
						if (soft_cap > 0.0f && resist > soft_cap && block != BLOCK_BEDROCK) resist = soft_cap;
						intensity -= (resist + 0.3f) * 0.3f;
					}
					if (intensity > 0.0f && (unsigned)(bx - cx) < REACH * 2u && (unsigned)(by - cy) < REACH * 2u && (unsigned)(bz - cz) < REACH * 2u && !(lost[bx - cx][by - cy] & 1u << (bz - cz))) {
						lost[bx - cx][by - cy] |= 1u << (bz - cz);
						++cells;
					}
					intensity -= 0.225f;
					px += dx;
					py += dy;
					pz += dz;
				}
			}
		}
	}
	/* Entities inside the radius, as Explosion.doExplosionA: the share of the blast reaching them is (1 - distance / radius) times how much of their box it can see; it sets the damage and the shove along the line from the blast to their eyes. */
	if (!spectator_mode) {
		f32 feet = player_y - PLAYER_EYE_HEIGHT;
		blast_hit_entity(x, y, z, radius, player_x, feet, player_z, 0.3f, PLAYER_HEIGHT, PLAYER_EYE_HEIGHT, -1);
	}
	for (i = 0; i < MOB_MAX; ++i) {
		if (!mobs[i].active) continue;
		blast_hit_entity(x, y, z, radius, mobs[i].x, mobs[i].y, mobs[i].z, mobs_half_width(i), mobs_height(i), mobs_height(i) * 0.85f, i);
	}
	for (i = 0; i < ENTITY_MAX; ++i) {
		Entity *e = &entities[i];
		f32 dx, dy, dz, dist, share, size;
		if (!e->active) continue;
		size = entity_def(e->kind)->size;
		dx = e->x - x;
		dy = e->y + size * 0.5f - y;
		dz = e->z - z;
		dist = sqrtf(dx * dx + dy * dy + dz * dz);
		if (dist > radius || dist < 0.0001f) continue;
		share = (1.0f - dist / radius) * blast_density(x, y, z, e->x, e->y, e->z, size * 0.5f, size);
		/* a dropped item or an orb has 5 health, so a hard blast destroys it */
		if ((share * share + share) * 0.5f * 8.0f * radius + 1.0f >= 5.0f) {
			e->active = 0;
			continue;
		}
		e->vx += dx / dist * share;
		e->vy += dy / dist * share;
		e->vz += dz / dist * share;
		e->ground = 0;
	}
	for (i = 0; i < TNT_MAX; ++i) {
		PrimedTnt *t = &primed_tnts[i];
		f32 dx, dy, dz, dist, share;
		if (!t->active) continue;
		dx = t->x - x;
		dy = t->y - y;
		dz = t->z - z;
		dist = sqrtf(dx * dx + dy * dy + dz * dz);
		if (dist > radius || dist < 0.0001f) continue;
		share = (1.0f - dist / radius) * blast_density(x, y, z, t->x, t->y - 0.49f, t->z, 0.49f, 0.98f);
		t->vx += dx / dist * share; /* so a chain of TNT throws itself about */
		t->vy += dy / dist * share;
		t->vz += dz / dist * share;
	}
	blast_things(x, y, z, radius);
	/* then the blocks go. Vanilla throws a puff from every cell; here an even sample of them does, to spare the particle pool. */
	stride = cells / PUFFS + 1;
	for (i = 0; i < REACH * 2; ++i) {
		for (j = 0; j < REACH * 2; ++j) {
			if (!lost[i][j]) continue;
			for (k = 0; k < REACH * 2; ++k) {
				int bx = cx + i, by = cy + j, bz = cz + k, block;
				if (!(lost[i][j] & 1u << k)) continue;
				if (seen++ % stride == 0) blast_puff(bx, by, bz, x, y, z, power);
				block = block_at(bx, by, bz);
				if (block == BLOCK_AIR || block_def(block)->hardness < 0.0f || is_fluid(block)) continue;
				if (block == BLOCK_TNT) {
					set_block(bx, by, bz, BLOCK_AIR); /* before it is lit, so nothing can light the same block twice */
					tnt_prime_chained(bx + 0.5f, by + 0.5f, bz + 0.5f); /* TNT in a blast is lit, with a short fuse */
					continue;
				}
				/* each lost block drops with a chance of one in the power */
				if (survival_active && proj_rand() * power < 1.0f && !farm_is_crop(block) && block != BLOCK_SNOW_LAYER) {
					int count, drop = block_natural_drop(block, &count);
					if (drop != BLOCK_AIR && count > 0) spawn_entity_item(bx + 0.5f, by + 0.3f, bz + 0.5f, drop, count);
				}
				set_block(bx, by, bz, BLOCK_AIR);
				if (block >= BLOCK_STONE_MONSTER_EGG && block <= BLOCK_CHISELED_STONE_BRICK_MONSTER_EGG) mobs_hatch_egg(bx, by, bz);
			}
		}
	}
	if (!blast_flaming) return;
	/* a ghast's fireball: one in three of the cells left bare over solid ground burns */
	for (i = 0; i < REACH * 2; ++i)
		for (j = 0; j < REACH * 2; ++j)
			for (k = 0; lost[i][j] && k < REACH * 2; ++k)
				if ((lost[i][j] & 1u << k) && block_at(cx + i, cy + j, cz + k) == BLOCK_AIR && is_opaque(block_at(cx + i, cy + j - 1, cz + k)) && proj_next() % 3u == 0) fire_light(cx + i, cy + j, cz + k);
}

/* A blast set off by a creeper: its damage source carries the creeper, so each victim is also knocked back from it. */
void explosion_by_mob(f32 x, f32 y, f32 z, f32 power)
{
	blast_by_mob = 1;
	explosion(x, y, z, power);
	blast_by_mob = 0;
}

static f32 proj_half_size(int kind)
{
	return kind == PROJ_LARGE_FIREBALL ? 0.5f : (kind == PROJ_SMALL_FIREBALL ? 0.15f : 0.125f);
}

/* Fraction along a to b where the segment enters the box, or -1. */
f32 segment_box_hit(const f32 a[3], const f32 b[3], const f32 lo[3], const f32 hi[3])
{
	f32 t0 = 0.0f, t1 = 1.0f;
	int k;
	for (k = 0; k < 3; ++k) {
		f32 d = b[k] - a[k], ta, tb;
		if (fabsf(d) < 1.0e-7f) {
			if (a[k] < lo[k] || a[k] > hi[k]) return -1.0f;
			continue;
		}
		ta = (lo[k] - a[k]) / d;
		tb = (hi[k] - a[k]) / d;
		if (ta > tb) {
			f32 t = ta;
			ta = tb;
			tb = t;
		}
		if (ta > t0) t0 = ta;
		if (tb < t1) t1 = tb;
		if (t0 > t1) return -1.0f;
	}
	return t0;
}

#define THING_BOAT 0x100
#define THING_CART 0x200
#define THING_HANGING 0x400

int thing_on_path(const f32 a[3], const f32 b[3], f32 margin, f32 *t)
{
	int i, found = 0;
	if ((i = boats_segment_hit(a, b, margin, t)) >= 0) found = THING_BOAT | i;
	if ((i = carts_segment_hit(a, b, margin, t)) >= 0) found = THING_CART | i;
	if ((i = relics_segment_hit(a, b, margin, t)) >= 0) found = THING_HANGING | i;
	return found;
}

void thing_struck(int thing, f32 amount, int blast)
{
	if (thing & THING_BOAT) boats_hurt(thing & 0xFF, amount);
	else if (thing & THING_CART) carts_hurt(thing & 0xFF, amount, blast);
	else if (thing & THING_HANGING) relics_knock(thing & 0xFF);
}

/* What a blast does to the boats, carts and hangings around it. */
static void blast_things(f32 x, f32 y, f32 z, f32 radius)
{
	static const struct { u16 kind, count; f32 hw, h; } sorts[3] = { { THING_BOAT, BOAT_MAX, 0.75f, 0.6f }, { THING_CART, CART_MAX, 0.49f, 0.7f }, { THING_HANGING, HANGING_MAX, 0.25f, 0.5f } };
	int s, i;
	for (s = 0; s < 3; ++s)
		for (i = 0; i < sorts[s].count; ++i) {
			f32 at[3], dx, dy, dz, dist, share;
			if (!(s == 0 ? boats_place_of(i, at) : s == 1 ? carts_place_of(i, at) : relics_place_of(i, at))) continue;
			dx = at[0] - x; dy = at[1] - y; dz = at[2] - z;
			dist = sqrtf(dx * dx + dy * dy + dz * dz);
			if (dist > radius || dist < 0.0001f) continue;
			share = (1.0f - dist / radius) * blast_density(x, y, z, at[0], at[1] - sorts[s].h * 0.5f, at[2], sorts[s].hw, sorts[s].h);
			if (s == 0) boats_push(i, dx / dist * share, dy / dist * share, dz / dist * share);
			else if (s == 1) carts_push(i, dx / dist * share, dy / dist * share, dz / dist * share);
			thing_struck(sorts[s].kind | i, floorf((share * share + share) * 0.5f * 8.0f * radius + 1.0f), 1);
		}
}

#define PROJ_SKULL_DAMAGE 8.0f

/* Fire immunity of mobs: blazes, ghasts, magma cubes and pigmen shrug off fireballs. */
static int mob_fire_immune(int kind)
{
	return kind == MOB_BLAZE || kind == MOB_GHAST || kind == MOB_MAGMA_CUBE || kind == MOB_PIGZOMBIE || kind == MOB_WITHER || kind == MOB_ENDER_DRAGON;
}

/* Applies a hit and ends the projectile. mob is the mob index hit, player says the player was hit. */
void explosion_soft_cap(f32 cap);

static int proj_on_thing; /* the hit is on a boat, a cart or a hanging */

/* EntityPotion looks for its victims in a box of four blocks each way and two up and down. */
static f32 potion_reach(const Projectile *p, f32 x, f32 feet, f32 z, f32 hw, f32 h)
{
	f32 dx = x - p->x, dy = feet - p->y, dz = z - p->z;
	if (fabsf(dx) > 4.125f + hw || fabsf(dz) > 4.125f + hw || feet > p->y + 2.25f || feet + h < p->y - 2.0f) return 0.0f;
	return 1.0f - sqrtf(dx * dx + dy * dy + dz * dz) / PROJ_POTION_RADIUS;
}

/* What a hit costs the player: a mob's shot goes by the difficulty as its blows do, a dispenser's or the player's own does not. */
static f32 proj_damage(const Projectile *p, f32 amount)
{
	return p->shooter == PROJECTILE_NO_SHOOTER ? amount : difficulty_scaled_damage(amount);
}

void explosion_flaming(f32 x, f32 y, f32 z, f32 power)
{
	blast_flaming = 1;
	explosion(x, y, z, power);
	blast_flaming = 0;
}

static void proj_hit(Projectile *p, int mob, int player)
{
	p->active = 0;
	if (p->kind == PROJ_LARGE_FIREBALL) {
		damage_kind = DMG_PROJECTILE;
		if (player && hurt_player(proj_damage(p, PROJ_LARGE_DAMAGE))) player_knockback(p->x - p->vx, p->z - p->vz);
		if (mob >= 0) {
			/* EntityLargeFireball.onImpact: one the player sent back does a ghast 1000 */
			if (p->deflected) {
				if (mobs[mob].kind == MOB_GHAST && !mobs[mob].dying) achievement_unlock(ACH_GHAST);
				mobs_deflected_hit(mob, mobs[mob].kind == MOB_GHAST ? 1000.0f : PROJ_LARGE_DAMAGE);
			}
			else mobs_arrow_damage(mob, PROJ_LARGE_DAMAGE, p->vx, p->vz);
		}
		explosion_flaming(p->x, p->y, p->z, 1.0f);
	} else if (p->kind == PROJ_WITHER_SKULL) {
		/* EntityWitherSkull.onImpact: eight damage, the wither effect on normal and hard, and a small blast */
		damage_kind = DMG_PROJECTILE;
		if (player && hurt_player(proj_damage(p, PROJ_SKULL_DAMAGE))) {
			player_knockback(p->x - p->vx, p->z - p->vz);
			if (world_settings.difficulty >= DIFFICULTY_NORMAL) effect_add(FX_WITHER, world_settings.difficulty == DIFFICULTY_HARD ? 800 : 200, 1);
		}
		if (mob >= 0 && !mobs[mob].dying) {
			mobs_arrow_damage(mob, PROJ_SKULL_DAMAGE, p->vx, p->vz);
			if (mobs[mob].dying) mobs_heal(p->shooter, 5.0f);
		}
		/* EntityWitherSkull: a blue one's blast gets through anything but the unbreakable */
		if (p->potion) explosion_soft_cap(0.8f);
		explosion(p->x, p->y, p->z, 1.0f);
		explosion_soft_cap(0.0f);
	} else if (p->kind == PROJ_SMALL_FIREBALL) {
		damage_kind = DMG_PROJECTILE;
		if (player && hurt_player(proj_damage(p, PROJ_SMALL_DAMAGE))) {
			player_knockback(p->x - p->vx, p->z - p->vz);
			if (survival_active) player_burn_ticks = fmaxf(player_burn_ticks, 100.0f);
		}
		if (mob >= 0 && !mob_fire_immune(mobs[mob].kind)) {
			mobs_arrow_damage(mob, PROJ_SMALL_DAMAGE, p->vx, p->vz);
			mobs_ignite(mob, 100.0f);
		}
		if (mob < 0 && !player && !proj_on_thing) {
			/* EntitySmallFireball.onImpact: fire in the open cell in front of the block it met */
			const int x = floor_to_int(p->x), y = floor_to_int(p->y), z = floor_to_int(p->z);
			if (y >= 0 && y < CHUNK_HEIGHT && block_at(x, y, z) == BLOCK_AIR) fire_light(x, y, z);
		}
	} else if (p->kind == PROJ_POTION) {
		/* EntityPotion.onImpact: everything within four blocks takes the effect, weakened by 1 - distance / 4 */
		f32 reach = player ? 1.0f : potion_reach(p, player_x, player_y - PLAYER_EYE_HEIGHT, player_z, PLAYER_RADIUS, PLAYER_HEIGHT);
		int fx, ticks, amp, i;
		proj_burst(p);
		if (!potion_effect(p->potion, &fx, &ticks, &amp)) return;
		if (fx == FX_HARM || fx == FX_HEAL) {
			f32 power = (f32)((fx == FX_HEAL ? 4 : 6) << amp);
			if (reach > 0.0f && !spectator_mode) {
				if (fx == FX_HEAL) { health += floorf(reach * power + 0.5f); if (health > HEALTH_MAX) health = HEALTH_MAX; }
				else if (hurt_player_raw(proj_damage(p, floorf(reach * power + 0.5f)))) player_knockback(p->x, p->z);
			}
			/* on mobs: harming hurts the living and healing the undead, and each mends the other */
			for (i = 0; i < MOB_MAX; ++i) {
				const Mob *m = &mobs[i];
				f32 mx, mz, r;
				int undead;
				if (!m->active || (i == p->shooter && m->kind == MOB_WITCH)) continue; /* its own magic cannot hurt a witch */
				mx = m->x - p->x; mz = m->z - p->z;
				r = i == mob ? 1.0f : potion_reach(p, m->x, m->y, m->z, mobs_half_width(i), mobs_height(i));
				if (r <= 0.0f) continue;
				undead = m->kind == MOB_ZOMBIE || m->kind == MOB_SKELETON || m->kind == MOB_PIGZOMBIE || m->kind == MOB_WITHER;
				if (m->kind == MOB_ENDER_DRAGON) continue;
				if ((fx == FX_HARM) != undead) {
					f32 harm = floorf(r * power + 0.5f) * (m->kind == MOB_WITCH ? 0.15f : 1.0f); /* a witch shrugs off most magic */
					damage_kind = DMG_MAGIC;
					if (p->shooter == PROJECTILE_NO_SHOOTER && m->kind != MOB_ENDERMAN) mobs_hurt_from(i, harm, player_x, player_z, 1);
					else mobs_arrow_damage(i, harm, mx, mz);
					damage_kind = DMG_GENERIC;
				}
				else mobs_heal(i, floorf(r * power + 0.5f));
			}
		} else {
			if (reach > 0.0f && !spectator_mode) {
				int t = (int)(reach * (f32)(ticks * 3 / 4) + 0.5f);
				if (t > 20) effect_add(fx, t, amp);
			}
			for (i = 0; i < MOB_MAX; ++i) {
				const Mob *m = &mobs[i];
				f32 r = !m->active ? 0.0f : i == mob ? 1.0f : potion_reach(p, m->x, m->y, m->z, mobs_half_width(i), mobs_height(i));
				int t = (int)(r * (f32)(ticks * 3 / 4) + 0.5f);
				if (m->active && r > 0.0f && t > 20) mobs_effect(i, fx, t, amp);
			}
		}
	} else {
		/* a thrown item only knocks what it hits, but snow hurts a blaze */
		/* thrown by the player, so it counts as the player's blow */
		if (mob >= 0 && mobs[mob].kind != MOB_ENDERMAN && p->shooter == PROJECTILE_NO_SHOOTER) mobs_hurt_from(mob, p->kind == PROJ_SNOWBALL && mobs[mob].kind == MOB_BLAZE ? PROJ_SNOWBALL_BLAZE_DAMAGE : 0.0f, player_x, player_z, 1);
		else if (mob >= 0) mobs_arrow_damage(mob, p->kind == PROJ_SNOWBALL && mobs[mob].kind == MOB_BLAZE ? PROJ_SNOWBALL_BLAZE_DAMAGE : 0.0f, p->vx, p->vz);
		proj_burst(p);
		if (p->kind == PROJ_EGG && (proj_next() >> 8) % 8 == 0) {
			/* EntityEgg.onImpact: one in eight hatches, and one in 32 of those gives four chicks */
			int i, chicks = (proj_next() >> 8) % 32 == 0 ? 4 : 1;
			for (i = 0; i < chicks; ++i) mobs_spawn_baby(MOB_CHICKEN, p->x, p->y, p->z);
		} else if (p->kind == PROJ_PEARL) {
			/* EntityEnderPearl.onImpact: the thrower goes where it broke and takes fall damage */
			player_teleport(p->x, p->y, p->z);
			damage_kind = DMG_FALL;
			hurt_player_raw(PROJ_PEARL_DAMAGE);
		} else if (p->kind == PROJ_XP_BOTTLE) {
			spawn_entity_xp(p->x, p->y, p->z, 3 + (int)((proj_next() >> 8) % 5) + (int)((proj_next() >> 8) % 5));
		}
	}
}

/* One move of at most a tick: block samples first, then mobs and the player along the same segment. */
static void proj_step(Projectile *p, f32 s)
{
	f32 a[3] = { p->x, p->y, p->z }, b[3];
	f32 half = proj_half_size(p->kind) + PROJ_HIT_MARGIN, best = 2.0f;
	f32 d[3], len;
	int steps, i, hit_mob = -1, hit_player = 0, thing;
	b[0] = a[0] + p->vx * s;
	b[1] = a[1] + p->vy * s;
	b[2] = a[2] + p->vz * s;
	d[0] = b[0] - a[0];
	d[1] = b[1] - a[1];
	d[2] = b[2] - a[2];
	len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	steps = (int)(len / PROJ_STEP) + 1;
	for (i = 1; i <= steps; ++i) {
		f32 t = (f32)i / (f32)steps;
		if (proj_blocked(a[0] + d[0] * t, a[1] + d[1] * t, a[2] + d[2] * t)) {
			best = (f32)(i - 1) / (f32)steps;
			break;
		}
	}
	if (best <= 1.0f) {
		/* The block stops it at the last free sample. */
		p->x = a[0] + d[0] * best;
		p->y = a[1] + d[1] * best;
		p->z = a[2] + d[2] * best;
		proj_hit(p, -1, 0);
		return;
	}
	if (p->shooter == PROJECTILE_NO_SHOOTER && (proj_thrown(p->kind) || p->kind == PROJ_POTION) && projectile_deflect_path(a, b)) {
		proj_hit(p, -1, 0);
		return;
	}
	{
		f32 t = 2.0f;
		int ignore = p->age < PROJ_IGNORE_SHOOTER || proj_thrown(p->kind) || p->kind == PROJ_POTION ? p->shooter : PROJECTILE_NO_SHOOTER;
		int found = mobs_segment_hit(a, b, half, ignore, &t);
		if (found >= 0) {
			hit_mob = found;
			best = t;
		}
	}
	if (p->shooter != PROJECTILE_NO_SHOOTER && !proj_thrown(p->kind) && !spectator_mode) {
		f32 lo[3] = { player_x - PLAYER_RADIUS - half, player_y - PLAYER_EYE_HEIGHT - half, player_z - PLAYER_RADIUS - half };
		f32 hi[3] = { player_x + PLAYER_RADIUS + half, player_y - PLAYER_EYE_HEIGHT + PLAYER_HEIGHT + half, player_z + PLAYER_RADIUS + half };
		f32 t = segment_box_hit(a, b, lo, hi);
		if (t >= 0.0f && t < best) {
			hit_player = 1;
			hit_mob = -1;
			best = t;
		}
	}
	thing = thing_on_path(a, b, half, &best);
	if (thing) {
		p->x = a[0] + d[0] * best;
		p->y = a[1] + d[1] * best;
		p->z = a[2] + d[2] * best;
		if (p->kind != PROJ_POTION) thing_struck(thing, p->kind == PROJ_LARGE_FIREBALL ? PROJ_LARGE_DAMAGE : p->kind == PROJ_SMALL_FIREBALL ? PROJ_SMALL_DAMAGE : p->kind == PROJ_WITHER_SKULL ? PROJ_SKULL_DAMAGE : 0.0f, 0);
		proj_on_thing = 1;
		proj_hit(p, -1, 0);
		proj_on_thing = 0;
		return;
	}
	if (hit_mob >= 0 || hit_player) {
		p->x = a[0] + d[0] * best;
		p->y = a[1] + d[1] * best;
		p->z = a[2] + d[2] * best;
		proj_hit(p, hit_mob, hit_player);
		return;
	}
	p->x = b[0];
	p->y = b[1];
	p->z = b[2];
}

/* EntityEnderEye.onUpdate: it closes on the point, rising or sinking to its height, and after four seconds drops or shatters. */
static void eye_step(Projectile *p, f32 s)
{
	f32 dx = p->ax - p->x, dz = p->az - p->z, dist = sqrtf(dx * dx + dz * dz), speed = sqrtf(p->vx * p->vx + p->vz * p->vz);
	p->x += p->vx * s;
	p->y += p->vy * s;
	p->z += p->vz * s;
	speed += (dist - speed) * 0.0025f * s;
	if (dist < 1.0f) {
		speed *= 0.8f;
		p->vy *= 0.8f;
	}
	if (dist > 0.001f) {
		p->vx = dx / dist * speed;
		p->vz = dz / dist * speed;
	}
	p->vy += ((p->y < p->ay ? 1.0f : -1.0f) - p->vy) * 0.015f * s;
	p->age += s;
	/* the purple trail of the portal particle, or bubbles */
	if (is_fluid(block_at(floor_to_int(p->x), floor_to_int(p->y), floor_to_int(p->z)))) {
		int k;
		for (k = 0; k < 4 && proj_rand() < s; ++k) spawn_bubble(p->x - p->vx * 0.25f, p->y - p->vy * 0.25f, p->z - p->vz * 0.25f, p->vx, p->vy, p->vz);
	} else if (proj_rand() < s)
		spawn_portal(p->x - p->vx * 0.25f + proj_rand() * 0.6f - 0.3f, p->y - p->vy * 0.25f - 0.5f, p->z - p->vz * 0.25f + proj_rand() * 0.6f - 0.3f, p->vx, p->vy, p->vz);
	if (p->age <= 80.0f) return;
	if (p->potion) spawn_entity_item(p->x, p->y, p->z, ITEM_ENDER_EYE, 1);
	else proj_burst(p);
	p->active = 0;
}

void projectiles_update(f32 ticks)
{
	int i;
	for (i = 0; i < PROJECTILE_MAX; ++i) {
		Projectile *p = &projectiles[i];
		f32 left = ticks;
		if (!p->active) continue;
		while (left > 0.0f && p->active) {
			f32 s = left < 1.0f ? left : 1.0f;
			int wet = is_fluid(block_at(floor_to_int(p->x), floor_to_int(p->y), floor_to_int(p->z)));
			left -= s;
			if (p->kind == PROJ_EYE) {
				eye_step(p, s);
				continue;
			}
			p->age += s;
			if (wet && proj_rand() < s) {
				int k;
				for (k = 0; k < 4; ++k) spawn_bubble(p->x - p->vx * 0.25f, p->y - p->vy * 0.25f, p->z - p->vz * 0.25f, p->vx, p->vy, p->vz);
			}
			proj_step(p, s);
			if (!p->active) break;
			if (proj_thrown(p->kind) || p->kind == PROJ_POTION) {
				p->vy -= (p->kind == PROJ_POTION ? PROJ_POTION_GRAVITY : p->kind == PROJ_XP_BOTTLE ? PROJ_XP_GRAVITY : PROJ_GRAVITY) * s;
				{
					f32 drag = powf(wet ? PROJ_WATER_DRAG : PROJ_AIR_DRAG, s);
					p->vx *= drag;
					p->vy *= drag;
					p->vz *= drag;
				}
			} else {
				f32 drag = powf(wet ? PROJ_WATER_DRAG : p->kind == PROJ_WITHER_SKULL && p->potion ? 0.73f : PROJ_FIREBALL_DRAG, s);
				p->vx = (p->vx + p->ax * s) * drag;
				p->vy = (p->vy + p->ay * s) * drag;
				p->vz = (p->vz + p->az * s) * drag;
				if (proj_rand() < s) spawn_smoke(p->x, p->y + 0.5f, p->z, 0.0f, 0.0f, 0.0f, 1.0f);
			}
			if (p->age > PROJ_LIFE || p->y < -64.0f) p->active = 0;
		}
	}
}

/* Billboard of an item sprite, as RenderFireball and RenderSnowball: a quad facing the camera, a quarter of its size below its centre. */
static void proj_quad(const Projectile *p, int item, f32 size, GXColor light)
{
	static const f32 corners[4][2] = { { -0.5f, 0.75f }, { 0.5f, 0.75f }, { 0.5f, -0.25f }, { -0.5f, -0.25f } };
	const f32 right[3] = { cosf(yaw), 0.0f, -sinf(yaw) };
	const f32 up[3] = { -sinf(yaw) * sinf(pitch), cosf(pitch), -cosf(yaw) * sinf(pitch) };
	FlatItem src;
	f32 u0, u1, v0, v1;
	int c;
	flat_item_source(&src, item, light);
	u0 = atlas_u(src.tile, 0.0f, src.grid);
	u1 = atlas_u(src.tile, 1.0f, src.grid);
	v0 = atlas_v(src.tile, 0.0f, src.grid);
	v1 = atlas_v(src.tile, 1.0f, src.grid);
	GX_LoadTexObj(src.tex, GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT6, 4);
	for (c = 0; c < 4; ++c) {
		f32 cx = corners[c][0] * size, cy = corners[c][1] * size;
		world_vertex(p->x + right[0] * cx + up[0] * cy, p->y + right[1] * cx + up[1] * cy, p->z + right[2] * cx + up[2] * cy);
		GX_Color4u8(light.r, light.g, light.b, 255);
		GX_TexCoord2f32(c == 0 || c == 3 ? u0 : u1, c < 2 ? v0 : v1);
	}
	GX_End();
}

/* RenderSnowball for anything else that flies as its item's picture, such as a rocket. */
void projectile_sprite(int item, f32 x, f32 y, f32 z)
{
	Projectile p;
	memset(&p, 0, sizeof p);
	p.x = x;
	p.y = y;
	p.z = z;
	setup_mob_pipeline();
	proj_quad(&p, item, 0.5f, light_color_at(floor_to_int(x), floor_to_int(y), floor_to_int(z)));
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_TRUE);
}

void projectiles_draw(void)
{
	int i, pipeline = 0;
	for (i = 0; i < PROJECTILE_MAX; ++i) {
		const Projectile *p = &projectiles[i];
		if (!p->active) continue;
		if (!pipeline) {
			setup_mob_pipeline();
			pipeline = 1;
		}
		if (p->kind == PROJ_WITHER_SKULL) {
			mobs_draw_wither_skull(p->x, p->y, p->z, p->vx, p->vy, p->vz, p->potion);
			continue;
		}
		proj_quad(p, proj_item(p->kind), p->kind == PROJ_LARGE_FIREBALL ? 2.0f : 0.5f,
			proj_thrown(p->kind) || p->kind == PROJ_POTION ? light_color_at(floor_to_int(p->x), floor_to_int(p->y), floor_to_int(p->z)) : (GXColor){ 255, 255, 255, 255 });
	}
	if (pipeline) {
		GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
		GX_SetZCompLoc(GX_TRUE);
	}
}
