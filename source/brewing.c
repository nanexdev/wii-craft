#include "brewing.h"
#include "blockdata.h"
#include "lighting.h"
#include "world.h"
#include "effects.h"
#include "items.h"
#include <stdio.h>
#include <string.h>

typedef struct {
	const char *name;
	u32 color; /* Potion.liquidColor */
	u8 fx;
	u16 ticks; /* 0 for an instant effect or none */
	u8 can_long, can_strong;
} PotionDef;

/* Durations are PotionHelper's: 3 minutes, 8 when extended, halved at level II, and times the effect's effectiveness (regeneration and poison 0.25, slowness and weakness 0.5). */
static const PotionDef potions[POT_COUNT] = {
	{ "Water Bottle", 0x385DC6, FX_NONE, 0, 0, 0 },
	{ "Awkward Potion", 0x385DC6, FX_NONE, 0, 0, 0 },
	{ "Mundane Potion", 0x385DC6, FX_NONE, 0, 0, 0 },
	{ "Thick Potion", 0x385DC6, FX_NONE, 0, 0, 0 },
	{ "Potion of Regeneration", 0xCD5CAB, FX_REGEN, 900, 1, 1 },
	{ "Potion of Swiftness", 0x7CAFC6, FX_SPEED, 3600, 1, 1 },
	{ "Potion of Fire Resistance", 0xE49A3A, FX_FIRE_RES, 3600, 1, 0 },
	{ "Potion of Healing", 0xF82423, FX_HEAL, 0, 0, 1 },
	{ "Potion of Night Vision", 0x1F1FA1, FX_NIGHT_VISION, 3600, 1, 0 },
	{ "Potion of Strength", 0x932423, FX_STRENGTH, 3600, 1, 1 },
	{ "Potion of Poison", 0x4E9331, FX_POISON, 900, 1, 1 },
	{ "Potion of Water Breathing", 0x2E5299, FX_WATER_BREATH, 3600, 1, 0 },
	{ "Potion of Invisibility", 0x7F8392, FX_INVIS, 3600, 1, 0 },
	{ "Potion of Slowness", 0x5A6C81, FX_SLOWNESS, 1800, 1, 0 },
	{ "Potion of Harming", 0x430A09, FX_HARM, 0, 0, 1 },
	{ "Potion of Weakness", 0x484D48, FX_WEAKNESS, 1800, 1, 0 },
};

int potion_listed(int n)
{
	int kind;
	for (kind = POT_REGEN; kind < POT_COUNT; ++kind) {
		if (n-- == 0) return kind;
		if (potions[kind].can_long && n-- == 0) return kind | POT_LONG;
		if (potions[kind].can_strong && n-- == 0) return kind | POT_STRONG;
	}
	return -1;
}

u32 potion_color(int wear)
{
	return potions[POT_KIND(wear)].color;
}

int potion_effect(int wear, int *fx, int *ticks, int *amp)
{
	const PotionDef *p = &potions[POT_KIND(wear)];
	int t = p->ticks;
	if (p->fx == FX_NONE) return 0;
	if (wear & POT_LONG) t = t * 8 / 3;
	if ((wear & POT_STRONG) && p->can_strong) t /= 2;
	*fx = p->fx;
	*ticks = t;
	*amp = (wear & POT_STRONG) && p->can_strong ? 1 : 0;
	return 1;
}

void potion_name(const ItemStack *stack, char *out, int size)
{
	snprintf(out, (size_t)size, "%s%s", stack->item == ITEM_SPLASH_POTION ? "Splash " : "", potions[POT_KIND(stack->wear)].name);
}

int brew_ingredient(int item)
{
	switch (item) {
	case ITEM_NETHER_WART: case ITEM_SUGAR: case ITEM_GHAST_TEAR: case ITEM_SPIDER_EYE: case ITEM_FERMENTED_SPIDER_EYE: case ITEM_MAGMA_CREAM:
	case ITEM_BLAZE_POWDER: case ITEM_GLISTERING_MELON: case ITEM_REDSTONE: case ITEM_GLOWSTONE_DUST: case ITEM_GUNPOWDER: case ITEM_GOLDEN_CARROT:
	case ITEM_PUFFERFISH:
		return 1;
	default:
		return 0;
	}
}

/* What the ingredient makes of one bottle. Returns 0 when it does nothing to it. */
static int brew_result(const ItemStack *bottle, int ingredient, ItemStack *out)
{
	int wear = bottle->wear, kind = POT_KIND(wear), mods = wear & (POT_LONG | POT_STRONG), made = -1;
	if (!bottle->count || (bottle->item != ITEM_POTION && bottle->item != ITEM_SPLASH_POTION)) return 0;
	*out = *bottle;
	switch (ingredient) {
	case ITEM_GUNPOWDER:
		/* water, awkward, thick and the longer mundane potion do not take it */
		if (bottle->item == ITEM_SPLASH_POTION || (kind < POT_REGEN && wear != POT_MUNDANE)) return 0;
		out->item = ITEM_SPLASH_POTION;
		return 1;
	case ITEM_NETHER_WART:
		if (wear == POT_WATER) made = POT_AWKWARD;
		break;
	case ITEM_GLOWSTONE_DUST:
		if (wear == POT_WATER) made = POT_THICK;
		else if (potions[kind].can_strong && !(mods & POT_STRONG)) made = kind | POT_STRONG;
		else if (kind >= POT_REGEN && (mods & POT_LONG)) made = kind == POT_BREATH ? kind | POT_STRONG : kind; /* one that has no second level only loses its length. Water breathing remembers it: a fermented eye then makes Harming II. */
		break;
	case ITEM_REDSTONE:
		if (wear == POT_WATER) made = POT_MUNDANE | POT_LONG;
		else if (potions[kind].can_long && !(mods & POT_LONG)) made = kind | POT_LONG;
		else if (kind >= POT_REGEN && (mods & POT_STRONG)) made = kind; /* healing and harming only lose their level */
		break;
	case ITEM_FERMENTED_SPIDER_EYE:
		if (kind < POT_REGEN) made = POT_WEAK | (mods & POT_LONG);
		else if (kind == POT_NIGHT) made = POT_INVIS | mods;
		else if (kind == POT_SWIFT || kind == POT_FIRE_RES) made = POT_SLOW | (mods & POT_LONG);
		else if (kind == POT_HEAL || kind == POT_POISON || kind == POT_BREATH) made = POT_HARM | (mods & POT_STRONG);
		else if (kind == POT_STRENGTH || kind == POT_REGEN) made = POT_WEAK | (mods & POT_LONG);
		break;
	default: {
		static const u16 makes[][2] = {
			{ ITEM_SUGAR, POT_SWIFT }, { ITEM_MAGMA_CREAM, POT_FIRE_RES }, { ITEM_GLISTERING_MELON, POT_HEAL }, { ITEM_GOLDEN_CARROT, POT_NIGHT },
			{ ITEM_BLAZE_POWDER, POT_STRENGTH }, { ITEM_SPIDER_EYE, POT_POISON }, { ITEM_GHAST_TEAR, POT_REGEN }, { ITEM_PUFFERFISH, POT_BREATH } };
		u32 i;
		for (i = 0; i < sizeof makes / sizeof makes[0]; ++i) {
			if (makes[i][0] != ingredient) continue;
			if (wear == POT_AWKWARD) made = makes[i][1];
			/* on plain water these only give a mundane potion, all but the golden carrot and the pufferfish */
			else if (wear == POT_WATER && ingredient != ITEM_GOLDEN_CARROT && ingredient != ITEM_PUFFERFISH) made = POT_MUNDANE;
		}
		break;
	}
	}
	if (made < 0) return 0;
	out->wear = (u8)made;
	return 1;
}

static int can_brew(const TileEntity *t)
{
	const ItemStack *in = &t->slots[BREW_INGREDIENT];
	ItemStack out;
	int i;
	if (!in->count) return 0;
	for (i = 0; i < BREW_BOTTLES; ++i)
		if (brew_result(&t->slots[i], in->item, &out)) return 1;
	return 0;
}

/* TileEntityBrewingStand.updateEntity: 400 ticks, given up when the ingredient changes. */
void brewing_tick(TileEntity *t)
{
	ItemStack *in = &t->slots[BREW_INGREDIENT];
	int i, bottles = 0;
	/* the block shows which arms hold a bottle */
	for (i = 0; i < BREW_BOTTLES; ++i)
		if (t->slots[i].count) bottles |= 1 << i;
	if (bdata_get(t->x, t->y, t->z) != bottles) {
		bdata_set(t->x, t->y, t->z, (u8)bottles);
		mark_neighbourhood_dirty(t->x, t->z);
	}
	if (t->cook > 0) {
		if (!can_brew(t) || t->burn != in->item) {
			t->cook = 0;
		} else if (--t->cook == 0) {
			for (i = 0; i < BREW_BOTTLES; ++i) {
				ItemStack out;
				if (brew_result(&t->slots[i], in->item, &out)) t->slots[i] = out;
			}
			if (--in->count == 0) memset(in, 0, sizeof *in);
		}
	} else if (can_brew(t)) {
		t->cook = BREW_TICKS;
		t->burn = in->item;
	}
}
