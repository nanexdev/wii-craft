#pragma once
#include "common.h"

#define MOB_MAX 40
#define MOB_STASH_MAX 512 /* animals put aside while the player is far from them */
#define MOB_BAT_HEIGHT 0.9f /* bat hit box height, the hang position uses it */
#define MOB_PATH_MAX 48 /* waypoints kept per path */
#define MOB_FUSE_TICKS 30.0f /* creeper fuse length */
#define MOB_DEATH_TICKS 20.0f /* length of the death fall */
#define MOB_DRAW_RANGE 40.0f /* blocks; farther mobs are not drawn */

typedef enum {
	MOB_PIG, MOB_COW, MOB_SHEEP, MOB_CHICKEN, MOB_ZOMBIE, MOB_SKELETON, MOB_CREEPER, MOB_SPIDER, MOB_WOLF, MOB_OCELOT, MOB_ENDERMAN, MOB_CAVE_SPIDER, MOB_SILVERFISH, MOB_PIGZOMBIE, MOB_SQUID, MOB_MUSHROOM_COW, MOB_BAT, MOB_SLIME, MOB_MAGMA_CUBE, MOB_GHAST, MOB_BLAZE, MOB_SNOW_GOLEM, MOB_VILLAGER, MOB_IRON_GOLEM, MOB_HORSE, MOB_WITCH, MOB_GIANT, MOB_WITHER, MOB_ENDER_DRAGON, MOB_ENDER_CRYSTAL, MOB_COUNT
} MobKind;

typedef enum { MOB_IDLE, MOB_WANDER, MOB_FLEE, MOB_CHASE } MobState;

typedef struct {
	u8 active;
	u8 kind;
	u8 state;
	u8 on_ground;
	u8 climbing;
	u8 moving;
	u8 turn_before_walk; /* one stationary alignment when leaving idle */
	u8 look_player; /* idle look target is the player, not the random spot */
	u8 path_len;
	u8 path_index;
	f32 x, y, z; /* feet position in blocks */
	f32 vy;
	f32 yaw; /* heading, forward is (sin, cos) */
	f32 body_yaw; /* drawn body yaw, eases toward the heading like Minecraft's body helper */
	f32 head_pitch; /* head pitch, radians, positive looks down */
	f32 air; /* 0 on the ground to 1 airborne, eased */
	f32 look_yaw; /* idle look target as a world direction, radians */
	f32 body_count; /* ticks the head has stayed near one direction */
	f32 head_ref; /* world direction the head was last counted still at */
	f32 look_pitch; /* idle look target pitch, radians */
	f32 look_timer; /* ticks left on the idle look */
	f32 head_yaw; /* head turn relative to the body, model space */
	f32 health;
	f32 walk; /* limb swing phase, radians */
	f32 age; /* active ticks, used by always-animating segmented mobs */
	f32 walk_amount; /* 0 standing to 1 walking, follows speed like Minecraft limbSwingAmount */
	f32 move_speed; /* blocks per tick moved this tick */
	f32 ambient_timer; /* ticks until the next random mob sound */
	f32 step_distance; /* blocks moved since the last mob footstep */
	f32 pace; /* walk speed ramp, 0 standing to 1 at full speed */
	f32 lift; /* visual height offset after a step or fall, decays to 0 */
	f32 think; /* ticks until the next decision */
	f32 timer; /* ticks left in the idle, wander or flee state */
	f32 attack_cd; /* ticks until the next melee hit */
	f32 fuse; /* creeper fuse, ticks */
	f32 burn; /* ticks left on fire from daylight or lava */
	f32 lava_time; /* ticks to the next lava burn */
	f32 see_time; /* ticks the target has been in sight, for ranged attackers */
	f32 shoot_timer; /* ticks until the next arrow, -1 when not counting */
	u8 ranged_hold; /* a ranged attacker in range stands still instead of closing in */
	u8 aiming; /* the bow is drawn */
	f32 anger; /* zombie pigman: ticks left angry at the player */
	f32 tick_acc; /* ticks since the last whole tick, for per-tick state machines */
	u8 hanging; /* bat hangs from a ceiling block */
	f32 vx, vz; /* velocity of free movers (squid, bat), blocks per tick */
	f32 rvec[3]; /* squid: random swim direction */
	f32 sq_rot; /* squid: tentacle cycle phase, 0 to 2 pi */
	f32 sq_rot_speed; /* squid: how fast the cycle runs */
	f32 sq_speed; /* squid: swim thrust, 1 right after a push and fading */
	f32 sq_spin_speed; /* squid: spin share of the thrust */
	f32 sq_spin; /* squid: body spin about its long axis, degrees */
	f32 sq_pitch; /* squid: body pitch, degrees */
	f32 sq_tentacle; /* squid: tentacle swing angle, radians */
	f32 idle_time; /* squid: ticks the player has been far, the swim stops after 100 */
	f32 spawn_cell[3]; /* bat: roaming target cell, centre of the block */
	u8 has_target; /* bat: spawn_cell is set */
	u8 variant; /* villager profession 0 to 4, horse coat 0 to 6 */
	u8 marking; /* horse markings 0 to 4 */
	u8 size; /* slime and magma cube size 1, 2 or 4 */
	u8 charging; /* ghast has its mouth open */
	u8 shots; /* blaze: fireballs fired in the current volley, 0 to 4 */
	f32 squish; /* slime: squash and stretch factor, eased */
	f32 squish_amount; /* slime: target of the squish, set on takeoff and landing */
	f32 strafe, forward; /* slime: movement input kept while airborne, vanilla moveStrafing and moveForward */
	f32 attack_counter; /* ghast: charge counter, fires at 20 and rests at -40 */
	f32 course_cd; /* ghast: ticks to the next course change */
	f32 wp[3]; /* ghast: waypoint */
	f32 height_offset; /* blaze: height it tries to hold over its target, blocks */
	f32 height_timer; /* blaze: ticks until the height offset is redrawn */
	f32 invuln; /* hurtResistantTime: ticks left of the post-hit protection */
	f32 last_damage; /* damage of the hit that started it */
	f32 hurt_time; /* ticks of red flash left */
	f32 death_time; /* ticks into the death fall, 20 removes the mob */
	f32 kvx, kvz; /* knockback velocity of walkers, blocks per tick */
	f32 fall_peak; /* highest y since the feet last touched the ground */
	f32 sound_time; /* livingSoundTime: ticks counted toward the next ambient sound */
	f32 grow_age; /* growingAge: negative while a baby, counting up to 0; positive is the breeding cooldown counting down */
	f32 love; /* inLove: ticks left looking for a mate */
	f32 mate_time; /* ticks spent next to the mate */
	f32 egg_time; /* chicken: ticks to the next egg, 0 before the first is set */
	f32 swish; /* horse: ticks into a tail swish, 0 when still */
	u8 color; /* sheep fleece colour 0 to 15 */
	u8 sheared; /* sheep without its wool */
	u8 follow; /* a social goal owns the path: 1 food in the player's hand, 2 parent, 3 mate */
	u8 dying; /* in the death fall, no longer thinking */
	u8 by_player; /* the player landed the last hit, so it drops experience */
	u8 in_water; /* body is in water */
	u8 saddled; /* a pig that can be ridden: it is kept and saved */
	u8 looting; /* Looting level of the last blow the player landed */
	u8 tame; /* a wolf, cat or horse that belongs to the player */
	u8 sitting; /* a tamed wolf or cat told to stay */
	u8 collar; /* wolf collar, as a fleece colour */
	u8 horse_armour; /* 0 none, 1 iron, 2 gold, 3 diamond */
	u8 temper; /* wild horse: 0 to 100, its chance to accept a rider */
	u8 prey; /* 1 + index of the mob a wolf or cat is after, 0 for none */
	u8 prey_kind; /* its kind, so a reused slot is not attacked */
	u8 stride; /* ridden horse: footfalls towards the next gallop */
	f32 max_health; /* horse: 15 to 30 hearts' halves */
	f32 run_speed; /* horse: movement speed attribute */
	f32 jump_strength; /* horse: jump strength attribute */
	f32 beg; /* wolf: head tilt, 0 to 1 */
	f32 rear; /* horse: drawn rearing, 0 to 1 */
	f32 rear_time; /* horse: ticks left on its hind legs */
	f32 scared; /* wild cat: ticks before it will look at a fish again */
	f32 tempt[4]; /* wild cat: where the player stood and looked */
	int goal[3]; /* cell of the last path search */
	int path[MOB_PATH_MAX][3];
	u8 horse_type; /* HORSE_HORSE to HORSE_SKELETON */
	u8 pack; /* 1 + the chest of a donkey or mule, 0 for none */
	u8 name; /* from a name tag (names.h), 0 for none */
	u8 leash; /* LEASH_PLAYER or LEASH_POST */
	u8 wet, shaking; /* wolf: soaked, and shaking it off */
	u8 perch; /* cat: 1 making for a chest, bed or furnace, 2 sitting on it */
	f32 shake; /* wolf: timeWolfIsShaking, 0 to 2 */
	f32 graze, graze_time; /* horse: head lowered 0 to 1, and ticks spent eating */
	f32 perch_time; /* cat: ticks left on its seat */
	int post[3]; /* the fence a leash is tied to */
	int perch_at[3];
} Mob;

extern Mob mobs[MOB_MAX];

/* what owns the path of a mob (Mob.follow), past the food (1), parent (2) and mate (3) of the passive animals */
enum { MOB_GOAL_OWNER = 4, MOB_GOAL_PREY, MOB_GOAL_FISH, MOB_GOAL_BUCK, MOB_GOAL_SHY, MOB_GOAL_BOLT, MOB_GOAL_LEAD };

int mobs_load_textures(void);
void mobs_reset(void);
void mobs_update(f32 ticks);
void mobs_draw(void);
int mobs_attack_view(void);
/* A live mob is under the crosshair and nearer than any block, so the dig button belongs to it. */
int mobs_in_view(void);
/* Egg kinds past MOB_COUNT are variants: the wither skeleton is a skeleton of type 1. */
#define MOBS_EGG_WITHER_SKELETON MOB_COUNT
#define MOBS_EGG_SKELETON_HORSE (MOB_COUNT + 1)
#define MOBS_EGG_ZOMBIE_HORSE (MOB_COUNT + 2)

/* EntityHorse.getHorseType, in its order */
enum { HORSE_HORSE, HORSE_DONKEY, HORSE_MULE, HORSE_ZOMBIE, HORSE_SKELETON };
/* A donkey's or mule's chest: three rows of five, kept apart from the mob and named by number. */
#define PACK_SLOTS 15
#define PACK_MAX 32
enum { LEASH_NONE, LEASH_PLAYER, LEASH_POST };
void mobs_spawn_egg(int kind, f32 x, f32 y, f32 z);
/* A newborn of the kind, as a chick from a thrown egg. */
void mobs_spawn_baby(int kind, f32 x, f32 y, f32 z);
f32 mobs_head_height(u8 kind);
/* True for a baby: it is half the size and its sounds are higher. */
int mobs_is_baby(const Mob *m);
/* Right click on the mob under the crosshair: feeding, shearing, dyeing. Returns 1 when the click was used. */
int mobs_use_view(void);
int mobs_dye_colour(int item);
/* Riding a saddled pig or a horse. */
int mobs_riding(void);
void mobs_dismount(void);
/* Forgets the rider without moving the player, for teleports and death. */
void mobs_leave(void);
/* A right click with a carrot on a stick while riding: a burst of speed. */
void mobs_carrot_boost(void);
/* The rider's stick and jump button this frame. */
void mobs_ride_input(f32 forward, f32 strafe, int jump);
/* The horse being ridden, or NULL. */
const Mob *mobs_ridden_horse(void);
/* The held charge of a horse's jump, 0 to 1. */
f32 mobs_jump_charge(void);
/* Opens the screen of the tamed horse under the rider, if on one. Returns 1 when it did. */
int mobs_open_mount(void);
/* The player hurt a mob, or a mob hurt the player: tamed wolves take it on. */
void mobs_pets_attack(const Mob *victim);
/* The saddle and armour items of a tamed horse within reach, for its screen. Returns 0 when there is none. */
int mobs_horse_gear(int index, int *saddle, int *armour);
void mobs_horse_set_gear(int index, int saddle, int armour);
/* The chest slots of a donkey or mule, or NULL. */
ItemStack *mobs_pack_slots(int index);
int mobs_horse_type(int index);
/* What the horse screen is headed with: the name tag, or the kind of horse. */
const char *mobs_horse_title(int index);
/* The chests of all donkeys and mules for the save, NULL when there is none. */
const void *mobs_packs(u32 *bytes);
void mobs_packs_restore(const void *data, u32 bytes);
/* Use on a fence: ties the led mobs to it, or frees those tied there. Returns 1 when it did either. */
int mobs_post_use(int x, int y, int z);
/* A cat sitting on the block keeps a chest shut. */
int mobs_cat_on(int x, int y, int z);
/* The name of the named mob under the crosshair, with the point its tag hangs at, or NULL. */
const char *mobs_name_in_view(f32 at[3]);
/* A persistent mob as it is kept while out of range and written to the save. */
typedef struct {
	f32 x, y, z, yaw, health, grow_age;
	u8 kind, variant, marking, color, sheared, saddled, size, leash;
	/* added after SECTION_MOBS, whose records end at leash, always 0 in them */
	u8 tame, sitting, collar, horse_armour, temper, horse_type, pack, name;
	f32 max_health, run_speed, jump_strength;
	s32 post[3]; /* added after SECTION_PETS, whose records end at jump_strength */
} MobRecord;
#define MOB_RECORD_PET_BYTES 52
#define MOB_RECORD_OLD_BYTES 32
/* Every persistent mob, live or put aside, into out (MOB_STASH_MAX + MOB_MAX records). Returns the count. */
int mobs_pack(MobRecord *out);
/* Takes saved records of stride bytes each; each returns to the world once the player is near it. */
void mobs_unpack(const u8 *in, int count, int stride);
/* Red, green and blue of a sheep's fleece colour. */
void mobs_fleece_rgb(int colour, u8 out[3]);
/* Hit box height of a live mob, which grows with slime size. */
f32 mobs_height(int index);
f32 mobs_half_width(int index);
/* Adds motion to a mob, as an explosion does. */
void mobs_ignite(int index, f32 ticks);
void mobs_lightning(f32 x, f32 y, f32 z);
/* A falling anvil hurts what is in its column. */
void mobs_hurt_cell(int x, int y, int z, f32 amount);
/* A monster within 8 blocks sideways and 5 up or down, which keeps the player awake. */
int mobs_monster_near(int x, int y, int z);
/* After a player's arrow: a skeleton shot dead from fifty blocks off is Sniper Duel. */
void mobs_arrow_landed(int index);
void mobs_push(int index, f32 vx, f32 vy, f32 vz);
/* A pumpkin was just placed at the cell: when two snow blocks lie under it, they and the pumpkin become a snow golem. Returns 1 when they did. */
int mobs_try_build_golem(int x, int y, int z);
void setup_mob_pipeline(void);
/* The horse of its screen, at an overlay point with the given size of a block. */
void mobs_draw_portrait(int index, f32 x, f32 y, f32 z, f32 unit_x, f32 unit_y);
/* Nearest mob box (grown by margin) crossed by the segment a to b, skipping mob index ignore. Returns the index and the segment fraction in t, or -1. */
int mobs_segment_hit(const f32 a[3], const f32 b[3], f32 margin, int ignore, f32 *t);
/* Damage from an arrow flying along (dx, dz). */
void mobs_arrow_damage(int index, f32 amount, f32 dx, f32 dz);
/* Hit from a point: knockback runs away from (from_x, from_z), by_player credits experience. */
void mobs_hurt_blast(int index, f32 amount, f32 from_x, f32 from_z, int knock);
void mobs_hurt_from(int index, f32 amount, f32 from_x, f32 from_z, int by_player); /* head pivot height above the feet, blocks; 0 if none */
/* The light a spawn sees, block or daylight. */
int mob_spawn_light(int x, int y, int z);
/* The number a villager trades under, given out the first time, and its profession 0 to 4; 0 when it will not trade. */
int mobs_trader(int index, int *profession);
void mobs_draw_miniature(int kind, f32 x, f32 y, f32 z, f32 turn);
int mob_is_monster(int kind);
