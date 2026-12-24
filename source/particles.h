#pragma once
#include "common.h"

/*
 * Small block chips, thrown by a block that breaks or is being mined, by running feet and by a landing.
 * Each chip is a camera-facing quad textured from a 4x4 sub-square of a block tile.
 */
typedef struct {
	f32 x, y, z; /* centre in blocks */
	f32 vx, vy, vz; /* blocks per tick */
	f32 age, life; /* ticks */
	f32 half; /* half edge in blocks */
	GXColor light; /* sky light in r, g and b and block light in a, as light_color_at gives it */
	u8 tint[3], alpha; /* colour of a sprite and how solid it is */
	u8 glow; /* a sprite as bright by night as by day */
	int tile; /* atlas tile, block or tint atlas */
	u8 tinted; /* 1 when sampled from the tint atlas */
	u8 on_ground; /* 1 while resting on a solid block */
	f32 cell_u, cell_v; /* sub-square offset of the tile, 0 to 3 quarter tiles, continuous as vanilla */
	u8 active;
	u8 type; /* ParticleType */
	u8 sprite; /* cell of the 16 by 16 particle sheet, for sprite types */
	f32 base; /* sprite scale at spawn: the half edge is 0.1 times the current scale */
	u32 fade; /* a firework spark: the colour it turns to */
	u8 sparks; /* and SPARK_ flags */
} Particle;

/* Chips come from the block atlas; every other type is a cell of textures/particle/particles.png. */
typedef enum { PT_CHIP, PT_SMOKE, PT_FLAME, PT_LAVA, PT_SPLASH, PT_BUBBLE, PT_DRIP_WATER, PT_DRIP_LAVA, PT_HEART, PT_EXPLODE, PT_FIREWORK, PT_NOTE, PT_GLYPH, PT_SPELL, PT_PORTAL, PT_CRIT, PT_VILLAGER, PT_FLASH, PT_DUST, PT_SNOW, PT_WAKE, PT_MOTE, PT_RAIN, PT_ITEM } ParticleType;

extern Particle particles[PARTICLE_MAX];
/* No slot from here on is active, so loops over the pool stop here. */
extern int particle_end;
extern int particle_live; /* how many were alive after the last update */

void spawn_break_particles(int block, int x, int y, int z);
/* The dust of a fall of more than three blocks on x, y, z (level event 2006). */
void spawn_landing_particles(int x, int y, int z, f32 fall);
/* EffectRenderer.addBlockHitEffects: a chip off the face being mined. box is the block's outline, x0 x1 y0 y1 z0 z1 from its corner; face as step counts them, 0 up, 1 down, 2 +z, 3 -z, 4 -x, 5 +x. */
void spawn_hit_particle(int block, int x, int y, int z, int face, const f32 *box);
/* A chip of the block under something that walks, thrown up behind it. */
void spawn_foot_particle(f32 x, f32 feet, f32 z, f32 width, f32 vx, f32 vy, f32 vz);
/* The rest are EntityFX of 1.7.10. Each takes a position and the motion to start with. */
void spawn_smoke(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz, f32 scale);
void spawn_flame(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz);
void spawn_lava_pop(f32 x, f32 y, f32 z);
void spawn_splash(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz);
void spawn_rain_drop(f32 x, f32 y, f32 z); /* EntityRainFX: what a raindrop leaves where it lands */
void spawn_bubble(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz);
void spawn_drip(f32 x, f32 y, f32 z, int lava);
/* EntityBreakingFX: a chip of an item's icon (eating crumbs), a random quarter of its texture. */
void spawn_item_crack(int item, f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz);
/* EntityNoteFX: the coloured note over a note block; pitch 0 to 1. */
void spawn_note(f32 x, f32 y, f32 z, f32 pitch);
/* EntityEnchantmentTableParticleFX: a letter that flies from a bookshelf, dx, dy, dz away, to the point over the table. */
void spawn_glyph(f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz);
/* EntitySpellParticleFX: a swirl of a potion's colour; instant is the starry sheet of healing, harming and witch magic. */
void spawn_spell(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz, u32 rgb, int instant);
/* EntityPortalFX: a violet mote that starts vx, vy, vz (and a block up) away and is drawn in to x, y, z. */
void particles_reset(void);
void spawn_portal(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz);
/* EntityCritFX: the grey star of a critical hit, or the blue-green one of an enchanted blow. */
void spawn_crit(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz, int magic);
/* EntityReddustFX: a puff of redstone dust. */
void spawn_dust(f32 x, f32 y, f32 z, f32 r, f32 g, f32 b);
/* EntityAuraFX: the green sparks of a pleased villager, the spores over mycelium and the specks of the void. */
void spawn_happy(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz);
void spawn_aura(f32 x, f32 y, f32 z);
/* EntityHeartFX with the thunder cloud of an angry villager. */
void spawn_angry(f32 x, f32 y, f32 z);
/* EntitySuspendFX: a still speck under water. */
void spawn_suspended(f32 x, f32 y, f32 z);
/* EntitySnowShovelFX: the white puffs a snow golem is built in. */
void spawn_snow_puff(f32 x, f32 y, f32 z);
/* EntityFishWakeFX: a drop of the line a fish draws towards the hook. */
void spawn_wake(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz);
/* The ten puffs of smoke before a dispenser (level event 2000), dx, dy, dz its way. */
void spawn_dispenser_smoke(int x, int y, int z, int dx, int dz);
/* EntityLiving.spawnExplosionParticle: twenty grey puffs out of a body whose feet are at x, y, z. */
void spawn_mob_puffs(f32 x, f32 y, f32 z, f32 half_width, f32 height);
/* The five crumbs of a tool that wore out, at x, y, z before a face looking along yaw and pitch. */
void spawn_tool_crumbs(int item, f32 x, f32 y, f32 z, f32 yaw, f32 pitch);
/* The fifteen green sparks bone meal leaves over a block (ItemDye.func_150918_a). */
void spawn_bonemeal(int x, int y, int z);
/* RenderGlobal's level event 2002: a bottle's shards and a hundred swirls of its colour. */
void spawn_potion_splash(f32 x, f32 y, f32 z, u32 rgb, int instant);
void spawn_heart(f32 x, f32 y, f32 z);
/* EntityExplodeFX: a grey puff that rises and thins out, from a mob's death or a blast. */
void spawn_explode_puff(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz);
/* Bubbles and splashes of something of the given width entering water at x, y, z with the given motion. */
void spawn_water_entry(f32 x, f32 y, f32 z, f32 width, f32 vx, f32 vy, f32 vz);
void update_particles(f32 ticks);
#define SPARK_TRAIL 1
#define SPARK_FLICKER 2
#define SPARK_FADE 4
void spawn_firework_flash(f32 x, f32 y, f32 z, u32 rgb); /* the glare as a star goes off */
void spawn_firework_spark(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz, u32 rgb, u32 fade, int flags);
