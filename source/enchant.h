#pragma once
#include "common.h"

/* The 24 enchantments of 1.7.10, in the order of their vanilla ids. */
enum {
	EN_PROTECTION, EN_FIRE_PROTECTION, EN_FEATHER_FALLING, EN_BLAST_PROTECTION, EN_PROJECTILE_PROTECTION, EN_RESPIRATION, EN_AQUA_AFFINITY, EN_THORNS,
	EN_SHARPNESS, EN_SMITE, EN_BANE, EN_KNOCKBACK, EN_FIRE_ASPECT, EN_LOOTING,
	EN_EFFICIENCY, EN_SILK_TOUCH, EN_UNBREAKING, EN_FORTUNE,
	EN_POWER, EN_PUNCH, EN_FLAME, EN_INFINITY,
	EN_LUCK_OF_THE_SEA, EN_LURE,
	EN_COUNT
};

/* What a hit is made of, for the protection enchantments. Set before hurting the player; it goes back to generic after each hit. */
enum { DMG_GENERIC, DMG_FIRE, DMG_FALL, DMG_BLAST, DMG_PROJECTILE, DMG_STARVE, DMG_MAGIC };
extern int damage_kind;

int ench_level(const ItemStack *stack, int ench);
int ench_count(const ItemStack *stack);
int ench_max(int ench); /* its highest level */
int ench_add(ItemStack *stack, int ench, int level); /* replaces the same one; 0 when all the places are taken */
/* "Sharpness III" for the i-th enchantment of a stack. */
void ench_name(const ItemStack *stack, int i, char *out, int size);
int held_ench(int ench); /* level on the held stack */
int armor_ench(int ench); /* highest level among the worn pieces */
/* Damage after the worn protection enchantments, as EnchantmentHelper.getEnchantmentModifierDamage and applyPotionDamageCalculations roll it. */
f32 ench_protect(f32 damage, int kind);
/* The same for any four worn stacks, a mob's too. */
f32 ench_protect_worn(const ItemStack *worn, f32 damage, int kind);
int item_used(const ItemStack *stack);
void item_set_used(ItemStack *stack, int used);
/* Unbreaking: 1 when a use of the stack is let off. */
int ench_saves_use(const ItemStack *stack);

/* Enchanting table. */
int ench_table_level(int item, int slot, int shelves);
/* Enchants the stack as a table offer of this level does. A book becomes an enchanted book. Returns 0 when nothing could be rolled. */
int ench_apply_table(ItemStack *stack, int level);
/* A random enchantment roll for loot, as the treasure in the fishing tables. */
void ench_apply_random(ItemStack *stack, int level);

/* One enchantment of any kind and level on the stack, as the librarian's books; returns the level. */
int ench_random_book(ItemStack *stack);

/* Anvil: the result of putting right (which may be empty) on left under the name typed, with the level cost and how many of right are used up. Returns 0 when there is no result. */
int anvil_result(const ItemStack *left, const ItemStack *right, const char *name, ItemStack *out, int *cost, int *used);
