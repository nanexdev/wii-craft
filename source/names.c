#include "names.h"
#include "brewing.h"
#include "recipes.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char names[ITEM_NAMES_MAX][ITEM_NAME_CHARS + 1];
static int name_count;

u8 name_intern(const char *text)
{
	int i;
	if (!text[0]) return 0;
	for (i = 0; i < name_count; ++i)
		if (!strncmp(names[i], text, ITEM_NAME_CHARS)) return (u8)(i + 1);
	if (name_count >= ITEM_NAMES_MAX) return 0;
	snprintf(names[name_count], sizeof names[0], "%s", text);
	return (u8)++name_count;
}

const char *name_get(u8 id)
{
	return id && id <= name_count ? names[id - 1] : NULL;
}

void names_reset(void)
{
	memset(names, 0, sizeof names);
	name_count = 0;
}

u8 *names_pack(u32 *bytes)
{
	u8 *out;
	*bytes = (u32)name_count * sizeof names[0];
	out = malloc(*bytes ? *bytes : 1);
	if (out) memcpy(out, names, *bytes);
	return out;
}

void names_unpack(const u8 *data, u32 bytes)
{
	int i, n = (int)(bytes / sizeof names[0]);
	if (n > ITEM_NAMES_MAX) n = ITEM_NAMES_MAX;
	names_reset();
	memcpy(names, data, (size_t)n * sizeof names[0]);
	for (i = 0; i < n; ++i) names[i][ITEM_NAME_CHARS] = 0;
	name_count = n;
}

void stack_default_name(const ItemStack *stack, char *out, int size)
{
	if (stack->item == ITEM_POTION || stack->item == ITEM_SPLASH_POTION) potion_name(stack, out, size);
	else if (stack->item == BLOCK_ANVIL && stack->wear) snprintf(out, (size_t)size, stack->wear > 1 ? "Very Damaged Anvil" : "Slightly Damaged Anvil");
	else item_display_name(stack->item, out, size);
}

void stack_display_name(const ItemStack *stack, char *out, int size)
{
	const char *own = name_get(stack->name);
	if (own) snprintf(out, (size_t)size, "%s", own);
	else stack_default_name(stack, out, size);
}
