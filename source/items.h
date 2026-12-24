#pragma once
#include "common.h"

int block_overlaps_player(int x, int y, int z);
int block_for_placement(int item);
extern int survival_active;
extern int survival_peaceful;
extern ItemStack inventory[INVENTORY_SLOTS];
extern int hotbar_selection;
extern int inventory_open;
extern ItemStack held_stack;
extern f32 health ;
extern f32 food ;
int block_natural_drop(int block, int *count);
extern f32 exhaustion;
extern f32 saturation; /* hunger buffer: exhaustion eats it before the food bar, not saved */
extern f32 heal_timer;
extern f32 starve_timer;
extern f32 fall_peak;
extern Entity entities[ENTITY_MAX];
extern u32 experience;
extern f32 break_progress;
extern f32 break_total;
extern int break_x, break_y, break_z;
f32 block_hardness(int block);
f32 block_break_seconds(int block);
int hand_block(void);
int hand_item(void);
void hand_item_damage(int amount);
extern ItemStack armor[4];
int armor_points(void);
f32 armor_absorb(f32 damage);
int hand_spawn_egg(void);
int item_egg_kind(int item); /* the mob an item is the spawn egg of, or -1 */
const ItemDef *item_def(int item);
int is_block_item(int item);
int item_stack_max(int item);
void consume_hand_item(void);
/* One of the held stack turns into another item, as a bucket does when it is emptied: the last of a stack stays in the hand, otherwise the new item goes to the inventory, or to the ground when that is full. Creative keeps what it holds. */
void hand_item_becomes(int item);
void armor_damage(int piece, int amount);
int player_level(void);
void player_take_levels(int levels);
int inventory_give(int item, int count);
int inventory_give_stack(const ItemStack *stack); /* wear and enchantments kept; returns how many did not fit */
int inventory_count(int item);
int inventory_take(int item);
void spawn_entity_item(f32 x, f32 y, f32 z, int item, int count);
void spawn_entity_xp(f32 x, f32 y, f32 z, int xp);
int random_between(int lo, int hi);
int xp_round(int hundredths);
void drop_all_items(void);
void spawn_entity_flung(f32 x, f32 y, f32 z, const ItemStack *stack, f32 vx, f32 vy, f32 vz);
int item_icon(int item); /* the frame to draw for an item with a moving picture */
void drop_stack(const ItemStack *stack); /* thrown out of the inventory */
const EntityDef *entity_def(int kind);
void open_inventory(void);
void close_inventory(void);
void break_target_block(void);
void update_entities(f32 ticks);
