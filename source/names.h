#pragma once
#include "common.h"

/* Names given to stacks on an anvil. A stack keeps the number of its name; the names are saved with the world. */
#define ITEM_NAME_CHARS 40
#define ITEM_NAMES_MAX 255

/* The number of a name, adding it when new. 0 for an empty name or when the table is full. */
u8 name_intern(const char *text);
/* The name of a number, or NULL for 0. */
const char *name_get(u8 id);
void names_reset(void);
u8 *names_pack(u32 *bytes);
void names_unpack(const u8 *data, u32 bytes);

/* What a stack is called without a name of its own, and what it is called. */
void stack_default_name(const ItemStack *stack, char *out, int size);
void stack_display_name(const ItemStack *stack, char *out, int size);
