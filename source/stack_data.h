#pragma once
#include "common.h"

/* What a stack carries in its tag beyond its wear: a leather piece's dye, a firework star's explosion, a rocket's stars. */

#define LEATHER_BROWN 0xA06540 /* ItemArmor's colour of undyed leather */
#define ROCKET_STARS 7 /* a paper and at least one gunpowder leave this many places in the grid */

enum { STAR_SMALL, STAR_LARGE, STAR_STAR, STAR_CREEPER, STAR_BURST };
#define STAR_TRAIL 1
#define STAR_FLICKER 2

typedef struct {
	u8 shape, flags;
	u16 colours, fades; /* one bit for each dye, in wool order */
} Star;

extern const u32 firework_rgb[16]; /* the dyes' firework colours, in wool order */

int is_leather_armor(int item);
/* The colour of a leather piece, and whether it has been dyed at all. */
u32 leather_rgb(u8 tag);
int leather_dyed(u8 tag);
/* RecipesArmorDyes: the dyes (as wool colours) mixed into what the piece already had. */
u8 leather_dye(u8 tag, const int *wool_colours, int count);

u8 star_write(const Star *star);
int star_read(u8 tag, Star *star); /* 0 for a star with no explosion */
u8 rocket_write(const u8 *star_tags, int count);
int rocket_read(u8 tag, u8 star_tags[ROCKET_STARS]); /* how many stars */

/* The layers of an item's icon: the tint of its own tile, and tiles drawn below or above it (-1 for none). */
typedef struct {
	int under, over;
	u32 rgb, under_rgb, over_rgb;
} IconLayers;
void icon_layers(int item, int wear, u8 tag, IconLayers *out);

/* The tooltip lines of a star or a rocket. Returns how many were written. */
int firework_lines(const ItemStack *stack, char lines[][48], int max);
