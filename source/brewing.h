#pragma once
#include "common.h"
#include "blockdata.h"

/* Potions of 1.7.10. A potion stack keeps its kind in the wear byte: the low four bits, with a flag for the longer (redstone) and the stronger (glowstone) brew. */
enum { POT_WATER, POT_AWKWARD, POT_MUNDANE, POT_THICK, POT_REGEN, POT_SWIFT, POT_FIRE_RES, POT_HEAL, POT_NIGHT, POT_STRENGTH, POT_POISON, POT_BREATH, POT_INVIS, POT_SLOW, POT_HARM, POT_WEAK, POT_COUNT };
#define POT_KIND(wear) ((wear) & 15)
#define POT_LONG 0x10
#define POT_STRONG 0x20

#define BREW_TICKS 400

/* Brewing stand slots: three bottles and the ingredient. */
enum { BREW_BOTTLES = 3, BREW_INGREDIENT = 3, BREW_SLOTS = 4 };

int brew_ingredient(int item);
void brewing_tick(TileEntity *t);

/* "Splash Potion of Swiftness"; its strength and length are lines of the tooltip */
void potion_name(const ItemStack *stack, char *out, int size);
/* The n-th potion that does anything, plain, longer and stronger ones each on their own, as a wear byte; -1 past the last. */
int potion_listed(int n);
u32 potion_color(int wear); /* 0xRRGGBB */
/* The effect of a potion as a drink: 0 for the plain ones. */
int potion_effect(int wear, int *fx, int *ticks, int *amp);
