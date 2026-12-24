#include "stack_data.h"
#include "brewing.h"
#include "names.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The kinds of data share the table of names, told apart by a first letter after a byte no typed name holds. */
#define DATA_MARK '\001'

const u32 firework_rgb[16] = { 0xF0F0F0, 0xEB8844, 0xC354CD, 0x6689D3, 0xDECF2A, 0x41CD34, 0xD88198, 0x434343, 0xABABAB, 0x287697, 0x7B2FBE, 0x253192, 0x51301A, 0x3B511A, 0xB3312C, 0x1E1B1B };

static const char *const colour_names[16] = { "White", "Orange", "Magenta", "Light Blue", "Yellow", "Lime", "Pink", "Gray", "Light Gray", "Cyan", "Purple", "Blue", "Brown", "Green", "Red", "Black" };
static const char *const shape_names[5] = { "Small Ball", "Large Ball", "Star-shaped", "Creeper-shaped", "Burst" };

static const char *data_of(u8 tag, char kind)
{
	const char *s = name_get(tag);
	return s && s[0] == DATA_MARK && s[1] == kind ? s + 2 : NULL;
}

int is_leather_armor(int item)
{
	return item == ITEM_LEATHER_HELMET || item == ITEM_LEATHER_CHESTPLATE || item == ITEM_LEATHER_LEGGINGS || item == ITEM_LEATHER_BOOTS;
}

int leather_dyed(u8 tag)
{
	return data_of(tag, 'c') != NULL;
}

u32 leather_rgb(u8 tag)
{
	const char *s = data_of(tag, 'c');
	return s ? (u32)strtoul(s, NULL, 16) : LEATHER_BROWN;
}

u8 leather_dye(u8 tag, const int *wool_colours, int count)
{
	/* EntitySheep.fleeceColorTable */
	static const f32 fleece[16][3] = {
		{ 1.0f, 1.0f, 1.0f }, { 0.85f, 0.5f, 0.2f }, { 0.7f, 0.3f, 0.85f }, { 0.4f, 0.6f, 0.85f }, { 0.9f, 0.9f, 0.2f }, { 0.5f, 0.8f, 0.1f }, { 0.95f, 0.5f, 0.65f }, { 0.3f, 0.3f, 0.3f },
		{ 0.6f, 0.6f, 0.6f }, { 0.3f, 0.5f, 0.6f }, { 0.5f, 0.25f, 0.7f }, { 0.2f, 0.3f, 0.7f }, { 0.4f, 0.3f, 0.2f }, { 0.4f, 0.5f, 0.2f }, { 0.6f, 0.2f, 0.2f }, { 0.1f, 0.1f, 0.1f }
	};
	int sum[3] = { 0, 0, 0 }, brightness = 0, n = 0, i, k, most;
	f32 want;
	char text[16];
	if (leather_dyed(tag)) {
		u32 had = leather_rgb(tag);
		int c[3] = { (int)(had >> 16) & 255, (int)(had >> 8) & 255, (int)had & 255 };
		brightness += c[0] > c[1] ? (c[0] > c[2] ? c[0] : c[2]) : (c[1] > c[2] ? c[1] : c[2]);
		for (k = 0; k < 3; ++k) sum[k] += c[k];
		++n;
	}
	for (i = 0; i < count; ++i) {
		int c[3];
		for (k = 0; k < 3; ++k) c[k] = (int)(fleece[wool_colours[i] & 15][k] * 255.0f);
		brightness += c[0] > c[1] ? (c[0] > c[2] ? c[0] : c[2]) : (c[1] > c[2] ? c[1] : c[2]);
		for (k = 0; k < 3; ++k) sum[k] += c[k];
		++n;
	}
	if (!n) return tag;
	for (k = 0; k < 3; ++k) sum[k] /= n;
	want = (f32)brightness / (f32)n;
	most = sum[0] > sum[1] ? (sum[0] > sum[2] ? sum[0] : sum[2]) : (sum[1] > sum[2] ? sum[1] : sum[2]);
	for (k = 0; k < 3; ++k) sum[k] = most ? (int)((f32)sum[k] * want / (f32)most) : 0;
	snprintf(text, sizeof text, "%cc%02x%02x%02x", DATA_MARK, sum[0] & 255, sum[1] & 255, sum[2] & 255);
	return name_intern(text);
}

u8 star_write(const Star *star)
{
	char text[24];
	snprintf(text, sizeof text, "%cs%u%u%04x%04x", DATA_MARK, star->shape, star->flags, star->colours, star->fades);
	return name_intern(text);
}

int star_read(u8 tag, Star *star)
{
	const char *s = data_of(tag, 's');
	unsigned shape, flags, colours, fades;
	memset(star, 0, sizeof *star);
	if (!s || sscanf(s, "%1u%1u%4x%4x", &shape, &flags, &colours, &fades) != 4 || shape > STAR_BURST) return 0;
	star->shape = (u8)shape;
	star->flags = (u8)flags;
	star->colours = (u16)colours;
	star->fades = (u16)fades;
	return 1;
}

u8 rocket_write(const u8 *star_tags, int count)
{
	char text[4 + 2 * ROCKET_STARS];
	int i, n = 2;
	if (!count) return 0;
	text[0] = DATA_MARK;
	text[1] = 'r';
	for (i = 0; i < count && i < ROCKET_STARS; ++i, n += 2) snprintf(text + n, 3, "%02x", star_tags[i]);
	text[n] = 0;
	return name_intern(text);
}

int rocket_read(u8 tag, u8 star_tags[ROCKET_STARS])
{
	const char *s = data_of(tag, 'r');
	int n = 0;
	unsigned v;
	while (s && n < ROCKET_STARS && s[n * 2] && sscanf(s + n * 2, "%2x", &v) == 1) star_tags[n++] = (u8)v;
	return n;
}

void icon_layers(int item, int wear, u8 tag, IconLayers *out)
{
	out->under = out->over = -1;
	out->rgb = out->under_rgb = out->over_rgb = 0xFFFFFF;
	if (item == ITEM_POTION || item == ITEM_SPLASH_POTION) {
		out->under = POTION_OVERLAY_ICON;
		out->under_rgb = potion_color(wear);
	} else if (is_leather_armor(item)) {
		out->rgb = leather_rgb(tag);
		out->over = LEATHER_OVERLAY_ICON + (item == ITEM_LEATHER_HELMET ? 0 : item == ITEM_LEATHER_CHESTPLATE ? 1 : item == ITEM_LEATHER_LEGGINGS ? 2 : 3);
	} else if (item == ITEM_FIREWORK_CHARGE) {
		/* ItemFireworkCharge: the overlay in the mean of the star's colours */
		Star star;
		int i, k, n = 0, sum[3] = { 0, 0, 0 };
		out->over = CHARGE_OVERLAY_ICON;
		out->over_rgb = 0x8A8A8A;
		if (!star_read(tag, &star)) return;
		for (i = 0; i < 16; ++i)
			if (star.colours & (1u << i)) {
				for (k = 0; k < 3; ++k) sum[k] += (int)(firework_rgb[i] >> (16 - 8 * k)) & 255;
				++n;
			}
		if (n) out->over_rgb = (u32)(sum[0] / n) << 16 | (u32)(sum[1] / n) << 8 | (u32)(sum[2] / n);
	}
}

/* "Red, Blue" for the bits of a colour mask */
static void colour_list(u16 mask, char *out, int size)
{
	int i, n = 0;
	out[0] = 0;
	for (i = 0; i < 16 && n < size; ++i)
		if (mask & (1u << i)) n += snprintf(out + n, (size_t)(size - n), "%s%s", n ? ", " : "", colour_names[i]);
}

static int star_lines(const Star *star, const char *indent, char lines[][48], int max)
{
	char list[40];
	int n = 0;
	if (n < max) snprintf(lines[n++], 48, "%s%s", indent, shape_names[star->shape]);
	if (n < max && star->colours) { colour_list(star->colours, list, sizeof list); snprintf(lines[n++], 48, "%s%s", indent, list); }
	if (n < max && star->fades) { colour_list(star->fades, list, sizeof list); snprintf(lines[n++], 48, "%sFade to %s", indent, list); }
	if (n < max && (star->flags & STAR_TRAIL)) snprintf(lines[n++], 48, "%sTrail", indent);
	if (n < max && (star->flags & STAR_FLICKER)) snprintf(lines[n++], 48, "%sTwinkle", indent);
	return n;
}

int firework_lines(const ItemStack *stack, char lines[][48], int max)
{
	Star star;
	int n = 0, i, count;
	u8 tags[ROCKET_STARS];
	if (stack->item == ITEM_FIREWORK_CHARGE) return star_read(stack->tag, &star) ? star_lines(&star, "", lines, max) : 0;
	if (stack->item != ITEM_FIREWORKS) return 0;
	if (stack->wear && n < max) snprintf(lines[n++], 48, "Flight Duration: %u", stack->wear);
	count = rocket_read(stack->tag, tags);
	for (i = 0; i < count; ++i)
		if (star_read(tags[i], &star)) n += star_lines(&star, "  ", lines + n, max - n);
	return n;
}
