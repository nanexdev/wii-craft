#pragma once
#include "common.h"

/*
 * Fireballs and thrown items: EntityLargeFireball, EntitySmallFireball, EntitySnowball, EntityEgg,
 * EntityEnderPearl and EntityExpBottle from 1.7.10,
 * plus the explosion a large fireball makes. Speeds are in blocks per game tick.
 */
#define PROJECTILE_MAX 24
#define PROJECTILE_NO_SHOOTER (-1)

typedef enum { PROJ_LARGE_FIREBALL, PROJ_SMALL_FIREBALL, PROJ_SNOWBALL, PROJ_POTION, PROJ_EGG, PROJ_PEARL, PROJ_XP_BOTTLE, PROJ_WITHER_SKULL, PROJ_EYE } ProjectileKind;

typedef struct {
	u8 active;
	u8 kind;
	u8 potion; /* what a splash potion holds */
	u8 deflected; /* a fireball the player sent back */
	s16 shooter; /* mob index, or PROJECTILE_NO_SHOOTER */
	f32 x, y, z;
	f32 vx, vy, vz; /* blocks per tick */
	f32 ax, ay, az; /* fireball acceleration, blocks per tick per tick */
	f32 age; /* ticks since launch */
} Projectile;

extern Projectile projectiles[PROJECTILE_MAX];

void projectiles_reset(void);
void projectiles_update(f32 ticks);
void projectiles_draw(void);

/* A fireball from (x, y, z) heading along (dx, dy, dz), as the EntityFireball constructor: the heading gets 0.4 of gaussian scatter and sets a 0.1 acceleration. */
Projectile *projectile_fireball(int kind, int shooter, f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz);
/* A thrown snowball, as EntityThrowable.setThrowableHeading. NULL when every slot is taken. */
Projectile *projectile_throw(int shooter, f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz, f32 speed, f32 inaccuracy);
/* The player throws the held item: snowball, egg, ender pearl (not in creative) or bottle o' enchanting. Returns 0 when the item is not thrown. */
int projectile_use(int item);
/* A splash potion thrown by a witch, EntityPotion with the witch's 0.75 speed and 8 inaccuracy: harming, it hurts the player within four blocks of where it breaks. */
void projectile_potion(int shooter, int potion, f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz);
/* A blow along the line of sight knocks a ghast's fireball back. Returns 1 when one was in reach. */
int projectile_deflect(const f32 origin[3], const f32 dir[3], f32 reach);
int projectile_deflect_path(const f32 a[3], const f32 b[3]);
/* Vanilla explosion: damages the player and mobs within 2 * power blocks and breaks the blocks its rays get through. */
void explosion(f32 x, f32 y, f32 z, f32 power);
/* The same, from a creeper: it also knocks its victims away from itself. */
void explosion_by_mob(f32 x, f32 y, f32 z, f32 power);
