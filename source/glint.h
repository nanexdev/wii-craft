#pragma once
#include "common.h"
#include "mesh.h"

/* The enchantment shimmer of 1.7.10: textures/misc/enchanted_item_glint.png scrolled across an item and cut to its shape.
   The caller has the item pipeline bound with the item atlas on TEXMAP0 and its alpha as the stage output. The glint takes TEXCOORD1 and the TEV stages after the caller's. */

/* 1 when a stack shimmers: enchanted, an enchanted book, or a potion with an effect. */
int item_glints(int item, int wear, const u8 *ench);

/* Sets up the extra stages from first_stage. squared is the in-world blend (source times source). */
void glint_bind(int first_stage, int squared);
/* Puts pass 0 or 1 over the atlas tile: in a slot (RenderItem) or on a held or dropped item (ItemRenderer). */
void glint_slot_pass(int pass, int tile, const AtlasGrid *grid);
void glint_world_pass(int pass, int tile, const AtlasGrid *grid);
/* Back to the caller's stage count. */
void glint_unbind(int stages);
