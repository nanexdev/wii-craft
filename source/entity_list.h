/* Entity types. One ENTITY_ENTRY line per type, in enum order.
 *
 * Fields (see EntityDef in common.h):
 *   size, attract_range, pull_accel, pull_max  per-type physics and reach
 *   carry        CARRY_ITEM stacks go to the inventory, CARRY_XP orbs add experience
 *   merge_same_block  only joins entities of the same block (stacks)
 *   draw         DRAW_ITEM is an item: a block cube when a full block, otherwise an extruded flat item, both from the atlas; DRAW_COLOR_CUBE is one colour
 *   color        colour for DRAW_COLOR_CUBE
 *
 * Shared timing (pickup delay, lifetime, gravity, merging and bobbing) lives in common.h.
 */

ENTITY_ENTRY(ITEM, EDEF(.name = "ITEM", .size = 0.25f, .attract_range = 2.5f, .pull_accel = 80.0f, .pull_max = 14.0f, .carry = CARRY_ITEM, .merge_same_block = 1, .draw = DRAW_ITEM))

ENTITY_ENTRY(XP, EDEF(.name = "XP", .size = 0.15f, .attract_range = 8.0f, .pull_accel = 16.0f, .pull_max = 8.0f, .carry = CARRY_XP, .draw = DRAW_COLOR_CUBE, .color = {120, 230, 60}))
