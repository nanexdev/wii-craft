#include "enchant.h"
#include "names.h"
#include "items.h"
#include "state.h"
#include <math.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <string.h>

/* Kinds of thing an enchantment can go on. */
#define C_SWORD (1u << 0)
#define C_DIGGER (1u << 1) /* pickaxe, shovel, axe */
#define C_BOW (1u << 2)
#define C_ROD (1u << 3)
#define C_HELMET (1u << 4)
#define C_CHEST (1u << 5)
#define C_LEGS (1u << 6)
#define C_BOOTS (1u << 7)
#define C_BREAKABLE (1u << 8)
#define C_AXE (1u << 9)
#define C_SHEARS (1u << 10)
#define C_ARMOR (C_HELMET | C_CHEST | C_LEGS | C_BOOTS)

typedef struct {
	const char *name;
	u8 weight, max;
	/* getMinEnchantability(level) is base + (level - 1) * step, getMaxEnchantability is that plus span, or span alone when fixed. */
	u8 base, step, span, fixed;
	u16 table, anvil; /* item kinds the table offers it on, and the anvil accepts it on */
} EnchantDef;

static const EnchantDef defs[EN_COUNT] = {
	[EN_PROTECTION] = { "Protection", 10, 4, 1, 11, 20, 0, C_ARMOR, C_ARMOR },
	[EN_FIRE_PROTECTION] = { "Fire Protection", 5, 4, 10, 8, 12, 0, C_ARMOR, C_ARMOR },
	[EN_FEATHER_FALLING] = { "Feather Falling", 5, 4, 5, 6, 10, 0, C_BOOTS, C_BOOTS },
	[EN_BLAST_PROTECTION] = { "Blast Protection", 2, 4, 5, 8, 12, 0, C_ARMOR, C_ARMOR },
	[EN_PROJECTILE_PROTECTION] = { "Projectile Protection", 5, 4, 3, 6, 15, 0, C_ARMOR, C_ARMOR },
	[EN_RESPIRATION] = { "Respiration", 2, 3, 10, 10, 30, 0, C_HELMET, C_HELMET },
	[EN_AQUA_AFFINITY] = { "Aqua Affinity", 2, 1, 1, 0, 40, 0, C_HELMET, C_HELMET },
	[EN_THORNS] = { "Thorns", 1, 3, 10, 20, 50, 0, C_CHEST, C_ARMOR },
	[EN_SHARPNESS] = { "Sharpness", 10, 5, 1, 11, 20, 0, C_SWORD, C_SWORD | C_AXE },
	[EN_SMITE] = { "Smite", 5, 5, 5, 8, 20, 0, C_SWORD, C_SWORD | C_AXE },
	[EN_BANE] = { "Bane of Arthropods", 5, 5, 5, 8, 20, 0, C_SWORD, C_SWORD | C_AXE },
	[EN_KNOCKBACK] = { "Knockback", 5, 2, 5, 20, 50, 0, C_SWORD, C_SWORD },
	[EN_FIRE_ASPECT] = { "Fire Aspect", 2, 2, 10, 20, 50, 0, C_SWORD, C_SWORD },
	[EN_LOOTING] = { "Looting", 2, 3, 15, 9, 50, 0, C_SWORD, C_SWORD },
	[EN_EFFICIENCY] = { "Efficiency", 10, 5, 1, 10, 50, 0, C_DIGGER, C_DIGGER | C_SHEARS },
	[EN_SILK_TOUCH] = { "Silk Touch", 1, 1, 15, 0, 50, 0, C_DIGGER, C_DIGGER | C_SHEARS },
	[EN_UNBREAKING] = { "Unbreaking", 5, 3, 5, 8, 50, 0, C_BREAKABLE, C_BREAKABLE },
	[EN_FORTUNE] = { "Fortune", 2, 3, 15, 9, 50, 0, C_DIGGER, C_DIGGER },
	[EN_POWER] = { "Power", 10, 5, 1, 10, 15, 0, C_BOW, C_BOW },
	[EN_PUNCH] = { "Punch", 2, 2, 12, 20, 25, 0, C_BOW, C_BOW },
	[EN_FLAME] = { "Flame", 2, 1, 20, 0, 50, 1, C_BOW, C_BOW },
	[EN_INFINITY] = { "Infinity", 1, 1, 20, 0, 50, 1, C_BOW, C_BOW },
	[EN_LUCK_OF_THE_SEA] = { "Luck of the Sea", 2, 3, 15, 9, 50, 0, C_ROD, C_ROD },
	[EN_LURE] = { "Lure", 2, 3, 15, 9, 50, 0, C_ROD, C_ROD },
};

/* A stored enchantment is its number in the high five bits and its level in the low three; 0 is an empty place. */
#define ENCH_BYTE(e, l) (u8)(((e) << 3) | (l))
#define ENCH_ID(b) ((b) >> 3)
#define ENCH_LVL(b) ((b) & 7)

int damage_kind;
static u32 seed;

static u32 rnd(void)
{
	if (!seed) seed = (u32)gettime() | 1u;
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

static int rnd_int(int n) { return n > 1 ? (int)((rnd() >> 8) % (u32)n) : 0; }
static f32 rnd_float(void) { return (f32)(rnd() >> 8) / 16777216.0f; }

int ench_max(int ench) { return defs[ench].max; }

int ench_level(const ItemStack *stack, int ench)
{
	int i;
	if (!stack->count) return 0;
	for (i = 0; i < ENCH_SLOTS; ++i)
		if (ENCH_LVL(stack->ench[i]) && ENCH_ID(stack->ench[i]) == ench) return ENCH_LVL(stack->ench[i]);
	return 0;
}

int ench_count(const ItemStack *stack)
{
	int i, n = 0;
	for (i = 0; i < ENCH_SLOTS; ++i) n += ENCH_LVL(stack->ench[i]) != 0;
	return n;
}

int ench_add(ItemStack *stack, int ench, int level)
{
	int i;
	for (i = 0; i < ENCH_SLOTS; ++i)
		if (ENCH_LVL(stack->ench[i]) && ENCH_ID(stack->ench[i]) == ench) {
			stack->ench[i] = ENCH_BYTE(ench, level);
			return 1;
		}
	for (i = 0; i < ENCH_SLOTS; ++i)
		if (!ENCH_LVL(stack->ench[i])) {
			stack->ench[i] = ENCH_BYTE(ench, level);
			return 1;
		}
	return 0;
}

void ench_name(const ItemStack *stack, int i, char *out, int size)
{
	static const char *const roman[8] = { "", "I", "II", "III", "IV", "V", "VI", "VII" };
	int e = ENCH_ID(stack->ench[i]);
	out[0] = 0;
	if (ENCH_LVL(stack->ench[i]) && e < EN_COUNT) snprintf(out, (size_t)size, "%s %s", defs[e].name, roman[ENCH_LVL(stack->ench[i])]);
}

int held_ench(int ench) { return ench_level(&inventory[hotbar_selection], ench); }

int armor_ench(int ench)
{
	int i, best = 0;
	for (i = 0; i < 4; ++i) {
		int level = ench_level(&armor[i], ench);
		if (level > best) best = level;
	}
	return best;
}

f32 ench_protect_worn(const ItemStack *worn, f32 damage, int kind)
{
	static const struct { u8 ench, kind; f32 scale; } protections[5] = {
		{ EN_PROTECTION, DMG_GENERIC, 0.75f }, { EN_FIRE_PROTECTION, DMG_FIRE, 1.25f }, { EN_FEATHER_FALLING, DMG_FALL, 2.5f },
		{ EN_BLAST_PROTECTION, DMG_BLAST, 1.5f }, { EN_PROJECTILE_PROTECTION, DMG_PROJECTILE, 1.5f },
	};
	int i, k, modifier = 0;
	if (kind == DMG_STARVE) return damage;
	for (i = 0; i < 4; ++i)
		for (k = 0; k < 5; ++k) {
			int level = ench_level(&worn[i], protections[k].ench);
			if (!level || (protections[k].ench != EN_PROTECTION && protections[k].kind != kind)) continue;
			modifier += floor_to_int((f32)(6 + level * level) / 3.0f * protections[k].scale);
		}
	if (modifier <= 0) return damage;
	if (modifier > 25) modifier = 25;
	modifier = ((modifier + 1) >> 1) + rnd_int((modifier >> 1) + 1);
	if (modifier > 20) modifier = 20;
	return damage * (f32)(25 - modifier) / 25.0f;
}

f32 ench_protect(f32 damage, int kind)
{
	return ench_protect_worn(armor, damage, kind);
}

int ench_saves_use(const ItemStack *stack)
{
	int level = ench_level(stack, EN_UNBREAKING);
	if (!level) return 0;
	/* armour takes the wear anyway six times in ten */
	if (!is_block_item(stack->item) && item_def(stack->item)->armor_slot && rnd_float() < 0.6f) return 0;
	return rnd_int(level + 1) > 0;
}

/* What an item is, for enchanting, and Item.getItemEnchantability of its material. */
static u32 item_kinds(int item)
{
	const ItemDef *def;
	u32 kinds = 0;
	if (is_block_item(item)) return 0;
	def = item_def(item);
	if (def->durability) kinds |= C_BREAKABLE;
	if (def->tool == TOOL_SWORD) kinds |= C_SWORD;
	if (def->tool == TOOL_PICKAXE || def->tool == TOOL_SHOVEL) kinds |= C_DIGGER;
	if (def->tool == TOOL_AXE) kinds |= C_DIGGER | C_AXE;
	if (def->tool == TOOL_SHEARS) kinds |= C_SHEARS;
	if (def->armor_slot) kinds |= C_HELMET << (def->armor_slot - 1);
	if (item == ITEM_BOW) kinds |= C_BOW;
	if (item == ITEM_FISHING_ROD) kinds |= C_ROD;
	return kinds;
}

static int enchantability(int item)
{
	const ItemDef *def;
	if (item == ITEM_BOOK || item == ITEM_BOW || item == ITEM_FISHING_ROD) return 1;
	if (is_block_item(item)) return 0;
	def = item_def(item);
	if (def->armor_slot) {
		if (item == ITEM_CHAINMAIL_HELMET || item == ITEM_CHAINMAIL_CHESTPLATE || item == ITEM_CHAINMAIL_LEGGINGS || item == ITEM_CHAINMAIL_BOOTS) return 12;
		if (item == ITEM_IRON_HELMET || item == ITEM_IRON_CHESTPLATE || item == ITEM_IRON_LEGGINGS || item == ITEM_IRON_BOOTS) return 9;
		if (item == ITEM_GOLD_HELMET || item == ITEM_GOLD_CHESTPLATE || item == ITEM_GOLD_LEGGINGS || item == ITEM_GOLD_BOOTS) return 25;
		return item == ITEM_DIAMOND_HELMET || item == ITEM_DIAMOND_CHESTPLATE || item == ITEM_DIAMOND_LEGGINGS || item == ITEM_DIAMOND_BOOTS ? 10 : 15;
	}
	if (def->tool != TOOL_SWORD && def->tool != TOOL_PICKAXE && def->tool != TOOL_SHOVEL && def->tool != TOOL_AXE) return 0;
	if (item == ITEM_GOLD_SWORD || item == ITEM_GOLD_PICKAXE || item == ITEM_GOLD_SHOVEL || item == ITEM_GOLD_AXE) return 22;
	return def->tier == 0 ? 15 : def->tier == 1 ? 5 : def->tier == 2 ? 14 : 10;
}

int ench_table_level(int item, int slot, int shelves)
{
	int i;
	if (!enchantability(item)) return 0;
	if (shelves > 15) shelves = 15;
	i = rnd_int(8) + 1 + (shelves >> 1) + rnd_int(shelves + 1);
	if (slot == 0) return i / 3 > 1 ? i / 3 : 1;
	if (slot == 1) return i * 2 / 3 + 1;
	return i > shelves * 2 ? i : shelves * 2;
}

static int compatible(int a, int b)
{
	int pa = a == EN_PROTECTION || a == EN_FIRE_PROTECTION || a == EN_FEATHER_FALLING || a == EN_BLAST_PROTECTION || a == EN_PROJECTILE_PROTECTION;
	int pb = b == EN_PROTECTION || b == EN_FIRE_PROTECTION || b == EN_FEATHER_FALLING || b == EN_BLAST_PROTECTION || b == EN_PROJECTILE_PROTECTION;
	int da = a >= EN_SHARPNESS && a <= EN_BANE, db = b >= EN_SHARPNESS && b <= EN_BANE;
	if (a == b) return 0;
	if (pa && pb) return a == EN_FEATHER_FALLING || b == EN_FEATHER_FALLING;
	if (da && db) return 0;
	if ((a == EN_SILK_TOUCH && b == EN_FORTUNE) || (a == EN_FORTUNE && b == EN_SILK_TOUCH)) return 0;
	return 1;
}

/* One of the candidates still standing, picked by weight; -1 when none. */
static int pick(const u8 *level_of_ench)
{
	int e, total = 0, r;
	for (e = 0; e < EN_COUNT; ++e)
		if (level_of_ench[e]) total += defs[e].weight;
	if (!total) return -1;
	r = rnd_int(total);
	for (e = 0; e < EN_COUNT; ++e)
		if (level_of_ench[e] && (r -= defs[e].weight) < 0) return e;
	return -1;
}

/* EnchantmentHelper.buildEnchantmentList, then ContainerEnchantment's handling of books. */
static int roll(ItemStack *stack, int item, int level)
{
	int book = item == ITEM_BOOK, ability = enchantability(item), e, i, k, value, count = 0, chance;
	u32 kinds = item_kinds(item);
	u8 candidate[EN_COUNT], chosen[ENCH_SLOTS], chosen_level[ENCH_SLOTS];
	f32 spread;
	if (ability <= 0) return 0;
	ability /= 2;
	ability = 1 + rnd_int((ability >> 1) + 1) + rnd_int((ability >> 1) + 1);
	value = ability + level;
	spread = (rnd_float() + rnd_float() - 1.0f) * 0.15f;
	value = (int)((f32)value * (1.0f + spread) + 0.5f);
	if (value < 1) value = 1;
	for (e = 0; e < EN_COUNT; ++e) {
		const EnchantDef *d = &defs[e];
		candidate[e] = 0;
		if (!book && !(d->table & kinds)) continue;
		for (i = 1; i <= d->max; ++i) {
			int lo = d->base + (i - 1) * d->step, hi = d->fixed ? d->span : lo + d->span;
			if (value >= lo && value <= hi) candidate[e] = (u8)i;
		}
	}
	e = pick(candidate);
	if (e < 0) return 0;
	chosen[count] = (u8)e;
	chosen_level[count++] = candidate[e];
	for (chance = value; rnd_int(50) <= chance && count < ENCH_SLOTS; chance >>= 1) {
		for (k = 0; k < EN_COUNT; ++k)
			for (i = 0; i < count; ++i)
				if (candidate[k] && !compatible(k, chosen[i])) candidate[k] = 0;
		e = pick(candidate);
		if (e < 0) break;
		chosen[count] = (u8)e;
		chosen_level[count++] = candidate[e];
	}
	/* a book keeps one fewer when the roll gave it several */
	k = book && count > 1 ? rnd_int(count) : -1;
	for (i = 0; i < count; ++i)
		if (i != k) ench_add(stack, chosen[i], chosen_level[i]);
	if (book) stack->item = ITEM_ENCHANTED_BOOK;
	return 1;
}

int ench_apply_table(ItemStack *stack, int level)
{
	if (!stack->count || ench_count(stack)) return 0;
	return roll(stack, stack->item, level);
}

int ench_random_book(ItemStack *stack)
{
	int e = rnd_int(EN_COUNT), level = 1 + rnd_int(defs[e].max);
	ench_add(stack, e, level);
	return level;
}

void ench_apply_random(ItemStack *stack, int level)
{
	roll(stack, stack->item == ITEM_ENCHANTED_BOOK ? ITEM_BOOK : stack->item, level);
}

/* Durability used up, in uses, and the stored byte for it. A byte is scaled when the item lasts longer than it can count. */
static int used_of(const ItemStack *s)
{
	int max = item_def(s->item)->durability;
	return max <= 255 ? s->wear : s->wear * max / 255;
}

static u8 wear_of(int item, int used)
{
	int max = item_def(item)->durability;
	return (u8)(max <= 255 ? used : used * 255 / max);
}

/* The uses a stack has had, and a setting of them, for gear a mob wears or lets fall. */
int item_used(const ItemStack *stack)
{
	return used_of(stack);
}

void item_set_used(ItemStack *stack, int used)
{
	stack->wear = wear_of(stack->item, used);
}

/* Item.getIsRepairable: what mends a tool or armour piece on the anvil. */
static int repairs(int item, int material)
{
	const ItemDef *def;
	if (is_block_item(item)) return 0;
	def = item_def(item);
	if (!def->durability || (!def->armor_slot && (def->tool < TOOL_PICKAXE || def->tool == TOOL_SHEARS))) return 0;
	if (def->armor_slot) {
		int ability = enchantability(item);
		int want = ability == 15 ? ITEM_LEATHER : ability == 25 ? ITEM_GOLD_INGOT : ability == 10 ? ITEM_DIAMOND : ITEM_IRON_INGOT;
		return material == want;
	}
	if (enchantability(item) == 22) return material == ITEM_GOLD_INGOT;
	if (def->tier == 0) return material >= BLOCK_OAK_PLANKS && material <= BLOCK_DARK_OAK_PLANKS;
	if (def->tier == 1) return material == BLOCK_COBBLESTONE;
	return material == (def->tier == 2 ? ITEM_IRON_INGOT : ITEM_DIAMOND);
}

/* ContainerRepair.updateRepairOutput, without the renaming. */
int anvil_result(const ItemStack *left, const ItemStack *right, const char *name, ItemStack *out, int *cost, int *used)
{
	ItemStack result = *left;
	int work = 0, prior, total, n = 0, i, book, max, rename = 0, renamed;
	char shown[64];
	*cost = 0;
	*used = 0;
	if (!left->count) return 0;
	book = right->count && right->item == ITEM_ENCHANTED_BOOK && ench_count(right);
	max = is_block_item(left->item) ? 0 : item_def(left->item)->durability;
	prior = left->repair + (right->count ? right->repair : 0);
	/* a new name costs 7 on a tool and 5 an item on a stack, and clearing one the same */
	stack_display_name(left, shown, sizeof shown);
	renamed = name[0] ? strcmp(name, shown) != 0 : left->name != 0;
	if (renamed) {
		rename = max ? 7 : left->count * 5;
		if (name[0] && left->name) prior += rename / 2;
		result.name = name_intern(name);
		work += rename;
	}
	if (!right->count) {
		/* a name alone */
	} else if (is_block_item(left->item)) {
		return 0;
	} else if (!book && repairs(left->item, right->item)) {
		int damage = used_of(left), step = damage < max / 4 ? damage : max / 4, k;
		if (step <= 0) return 0;
		for (k = 0; step > 0 && k < right->count; ++k) {
			damage -= step;
			work += (step / 100 > 1 ? step / 100 : 1) + ench_count(&result);
			step = damage < max / 4 ? damage : max / 4;
		}
		result.wear = wear_of(left->item, damage);
		*used = k;
	} else {
		if (!book && (left->item != right->item || !max)) return 0;
		if (max && !book) {
			int a = max - used_of(left), b = max - used_of(right), bonus = b + max * 12 / 100, damage = max - (a + bonus);
			if (damage < 0) damage = 0;
			if (damage < used_of(left)) {
				result.wear = wear_of(left->item, damage);
				work += bonus / 100 > 1 ? bonus / 100 : 1;
			}
		}
		for (i = 0; i < ENCH_SLOTS; ++i) {
			int e = ENCH_ID(right->ench[i]), theirs = ENCH_LVL(right->ench[i]), mine, level, weight, fits, other;
			if (!theirs || e >= EN_COUNT) continue;
			mine = ench_level(&result, e);
			level = mine == theirs ? theirs + 1 : theirs > mine ? theirs : mine;
			fits = (defs[e].anvil & item_kinds(left->item)) != 0 || left->item == ITEM_ENCHANTED_BOOK;
			for (other = 0; other < EN_COUNT; ++other)
				if (other != e && ench_level(&result, other) && !compatible(e, other)) {
					fits = 0;
					work += level - mine;
				}
			if (!fits) continue;
			if (level > defs[e].max) level = defs[e].max;
			if (!ench_add(&result, e, level)) continue;
			weight = defs[e].weight >= 10 ? 1 : defs[e].weight >= 5 ? 2 : defs[e].weight >= 2 ? 4 : 8;
			if (book) weight = weight / 2 > 1 ? weight / 2 : 1;
			work += weight * (level - mine);
		}
		*used = 1;
	}
	if (work <= 0) return 0;
	/* the price adds every enchantment of the result and what earlier work on either item left behind */
	total = prior;
	for (i = 0; i < ENCH_SLOTS; ++i) {
		int e = ENCH_ID(result.ench[i]), level = ENCH_LVL(result.ench[i]), weight;
		if (!level || e >= EN_COUNT) continue;
		weight = defs[e].weight >= 10 ? 1 : defs[e].weight >= 5 ? 2 : defs[e].weight >= 2 ? 4 : 8;
		if (book) weight = weight / 2 > 1 ? weight / 2 : 1;
		total += ++n + level * weight;
	}
	if (book) total = total / 2 > 1 ? total / 2 : 1;
	*cost = total + work;
	if (rename == work && rename > 0 && *cost >= 40) *cost = 39; /* naming alone is never too expensive */
	{
		int after = result.repair;
		if (right->count && after < right->repair) after = right->repair;
		if (result.name) after -= 9;
		if (after < 0) after = 0;
		result.repair = (u8)(after > 250 ? 252 : after + 2);
	}
	*out = result;
	return 1;
}
