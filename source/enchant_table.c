#include "enchant_table.h"
#include "blocks.h"
#include "lighting.h"
#include "mobs.h"
#include "sd_assets.h"
#include "state.h"
#include "world.h"
#include "worldgen.h"
#include <math.h>
#include <stdlib.h>

#define BOOK_MAX 16
#define BOOK_VIEW 64.0f /* TileEntitySpecialRenderer draws up to here */

typedef struct {
	s32 x, y, z;
	u8 used;
	f32 age; /* ticks, for the hovering */
	f32 open, turn, turn_to; /* open 0 to 1; turn and turn_to are the book's heading and the one it heads for */
	f32 page, page_to, page_speed; /* pages turned so far, how many to turn to */
} Book;

static Book books[BOOK_MAX];
static TPLFile book_tpl;
static GXTexObj book_tex;
static int book_ready;

void enchant_table_register(int x, int y, int z)
{
	int i, slot = -1;
	for (i = 0; i < BOOK_MAX; ++i) {
		if (!books[i].used) { if (slot < 0) slot = i; }
		else if (books[i].x == x && books[i].y == y && books[i].z == z) return;
	}
	if (slot < 0) return;
	memset(&books[slot], 0, sizeof books[slot]);
	books[slot].x = x;
	books[slot].y = y;
	books[slot].z = z;
	books[slot].used = 1;
}

static f32 half_turn(f32 a)
{
	while (a >= PI) a -= 2.0f * PI;
	while (a < -PI) a += 2.0f * PI;
	return a;
}

/* One tick: near the player the book opens, faces them and leafs through itself, and otherwise it closes and turns slowly. */
static void book_tick(Book *b)
{
	f32 dx = player_x - (b->x + 0.5f), dy = player_y - (b->y + 0.5f), dz = player_z - (b->z + 0.5f), step;
	if (dx * dx + dy * dy + dz * dz < 9.0f) {
		b->turn_to = atan2f(dz, dx);
		b->open += 0.1f;
		if (b->open < 0.5f || rand() % 40 == 0) {
			int by;
			do by = rand() % 4 - rand() % 4; while (!by);
			b->page_to += (f32)by;
		}
	} else {
		b->turn_to += 0.02f;
		b->open -= 0.1f;
	}
	b->turn_to = half_turn(b->turn_to);
	b->turn = half_turn(b->turn + half_turn(b->turn_to - b->turn) * 0.4f);
	b->open = b->open < 0.0f ? 0.0f : b->open > 1.0f ? 1.0f : b->open;
	step = (b->page_to - b->page) * 0.4f;
	step = step < -0.2f ? -0.2f : step > 0.2f ? 0.2f : step;
	b->page_speed += (step - b->page_speed) * 0.9f;
	b->page += b->page_speed;
	b->age += 1.0f;
	if (b->age > 12000.0f) b->age -= 1200.0f * PI; /* a whole number of the hovering's and the covers' swings */
}

void enchant_tables_update(f32 ticks)
{
	static f32 carry;
	int i, steps;
	carry += ticks;
	steps = (int)carry;
	carry -= (f32)steps;
	if (steps > 4) steps = 4;
	for (i = 0; i < BOOK_MAX && steps > 0; ++i) {
		int k;
		if (!books[i].used) continue;
		if (find_ready_chunk(chunk_coordinate(books[i].x), chunk_coordinate(books[i].z)) == NULL || block_at(books[i].x, books[i].y, books[i].z) != BLOCK_ENCHANTING_TABLE) {
			books[i].used = 0;
			continue;
		}
		for (k = 0; k < steps; ++k) book_tick(&books[i]);
	}
}

/* Where the book's own axes point in the world: turned about Y to its heading, then leant back 80 degrees. */
typedef struct { f32 at[3], axis[3][3]; } BookPose;

/*
 * ModelBook's boxes hang on a hinge at (hinge_x, 0, hinge_z) and swing about Y by angle. A box is lo to lo + size pixels from the hinge.
 * The sheet is laid out as every model box: sides, then front and back, below the top and the bottom.
 */
static void book_box(const BookPose *pose, GXColor light, f32 hinge_x, f32 hinge_z, f32 angle, const f32 lo[3], const f32 size[3], f32 u, f32 v)
{
	/* corner picks of a face, x y z as 0 or 1, from its top left on the sheet and round */
	static const u8 corner[6][4][3] = {
		{{0,0,0},{1,0,0},{1,1,0},{0,1,0}}, {{1,0,1},{0,0,1},{0,1,1},{1,1,1}},
		{{0,0,1},{0,0,0},{0,1,0},{0,1,1}}, {{1,0,0},{1,0,1},{1,1,1},{1,1,0}},
		{{0,0,1},{1,0,1},{1,0,0},{0,0,0}}, {{0,1,1},{1,1,1},{1,1,0},{0,1,0}},
	};
	static const s8 normal[6][3] = { {0,0,-1}, {0,0,1}, {-1,0,0}, {1,0,0}, {0,-1,0}, {0,1,0} };
	const f32 c = cosf(angle), s = sinf(angle), w = size[0], h = size[1], d = size[2] > 0.5f ? size[2] : 0.0f;
	const f32 sheet[6][4] = { /* u, v, width, height */
		{ u + d, v + d, w, h }, { u + d + w + d, v + d, w, h }, { u, v + d, d, h }, { u + d + w, v + d, d, h }, { u + d, v, w, d }, { u + d + w, v, w, d } };
	int face, i, k;
	for (face = 0; face < (d > 0.0f ? 6 : 2); ++face) {
		f32 p[4][3], n[3], local[3], away = 0.0f, glare = 0.4f, sum;
		GXColor lit;
		local[0] = normal[face][0] * c + normal[face][2] * s;
		local[1] = normal[face][1];
		local[2] = -normal[face][0] * s + normal[face][2] * c;
		for (k = 0; k < 3; ++k) n[k] = pose->axis[0][k] * local[0] + pose->axis[1][k] * local[1] + pose->axis[2][k] * local[2];
		for (i = 0; i < 4; ++i) {
			f32 x = lo[0] + corner[face][i][0] * size[0], y = lo[1] + corner[face][i][1] * size[1], z = lo[2] + corner[face][i][2] * size[2];
			local[0] = (hinge_x + x * c + z * s) * 0.0625f;
			local[1] = y * 0.0625f;
			local[2] = (hinge_z - x * s + z * c) * 0.0625f;
			for (k = 0; k < 3; ++k) p[i][k] = pose->at[k] + pose->axis[0][k] * local[0] + pose->axis[1][k] * local[1] + pose->axis[2][k] * local[2];
		}
		away = n[0] * (player_x - p[0][0]) + n[1] * (player_y - p[0][1]) + n[2] * (player_z - p[0][2]);
		if (away <= 0.0f) continue; /* a leaf has no thickness: only the side toward the eye may be drawn */
		/* RenderHelper.enableStandardItemLighting: two lamps of 0.6 over 0.4 all round */
		sum = n[0] * 0.1617f + n[1] * 0.8085f - n[2] * 0.5659f;
		if (sum > 0.0f) glare += 0.6f * sum;
		sum = -n[0] * 0.1617f + n[1] * 0.8085f + n[2] * 0.5659f;
		if (sum > 0.0f) glare += 0.6f * sum;
		if (glare > 1.0f) glare = 1.0f;
		lit.r = (u8)(light.r * glare);
		lit.g = (u8)(light.g * glare);
		lit.b = (u8)(light.b * glare);
		lit.a = (u8)(light.a * glare);
		GX_Begin(GX_QUADS, GX_VTXFMT6, 4);
		for (i = 0; i < 4; ++i) {
			world_vertex(p[i][0], p[i][1], p[i][2]);
			GX_Color4u8(lit.r, lit.g, lit.b, lit.a);
			GX_TexCoord2f32((sheet[face][0] + (i == 1 || i == 2 ? sheet[face][2] : 0.0f)) / 64.0f, (sheet[face][1] + (i >= 2 ? sheet[face][3] : 0.0f)) / 32.0f);
		}
		GX_End();
	}
}

static f32 page_swing(f32 page, f32 offset)
{
	f32 f = page + offset;
	f = (f - floorf(f)) * 1.6f - 0.3f;
	return f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
}

static void draw_book(const Book *b)
{
	static const f32 left[3] = { -6.0f, -5.0f, 0.0f }, right[3] = { 0.0f, -5.0f, 0.0f }, cover[3] = { 6.0f, 10.0f, 0.0f };
	static const f32 spine[3] = { -1.0f, -5.0f, 0.0f }, spine_size[3] = { 2.0f, 10.0f, 0.0f };
	static const f32 back[3] = { 0.0f, -4.0f, -0.99f }, front[3] = { 0.0f, -4.0f, -0.01f }, block[3] = { 5.0f, 8.0f, 1.0f };
	static const f32 leaf[3] = { 0.0f, -4.0f, 0.0f }, leaf_size[3] = { 5.0f, 8.0f, 0.0f };
	const f32 lean_c = 0.173648f, lean_s = 0.984808f; /* 80 degrees */
	f32 swing = (sinf(b->age * 0.02f) * 0.1f + 1.25f) * b->open, out = sinf(swing), c = cosf(-b->turn), s = sinf(-b->turn);
	GXColor light = light_color_at(b->x, b->y, b->z);
	BookPose pose;
	pose.at[0] = b->x + 0.5f;
	pose.at[1] = b->y + 0.85f + sinf(b->age * 0.1f) * 0.01f;
	pose.at[2] = b->z + 0.5f;
	pose.axis[0][0] = lean_c * c; pose.axis[0][1] = lean_s; pose.axis[0][2] = -lean_c * s;
	pose.axis[1][0] = -lean_s * c; pose.axis[1][1] = lean_c; pose.axis[1][2] = lean_s * s;
	pose.axis[2][0] = s; pose.axis[2][1] = 0.0f; pose.axis[2][2] = c;
	book_box(&pose, light, 0.0f, -1.0f, PI + swing, left, cover, 0.0f, 0.0f);
	book_box(&pose, light, 0.0f, 1.0f, -swing, right, cover, 16.0f, 0.0f);
	book_box(&pose, light, 0.0f, 0.0f, PI * 0.5f, spine, spine_size, 12.0f, 0.0f);
	book_box(&pose, light, out, 0.0f, swing, back, block, 0.0f, 10.0f);
	book_box(&pose, light, out, 0.0f, -swing, front, block, 12.0f, 10.0f);
	book_box(&pose, light, out, 0.0f, swing - swing * 2.0f * page_swing(b->page, 0.25f), leaf, leaf_size, 24.0f, 10.0f);
	book_box(&pose, light, out, 0.0f, swing - swing * 2.0f * page_swing(b->page, 0.75f), leaf, leaf_size, 24.0f, 10.0f);
}

void enchant_tables_draw(void)
{
	int i, any = 0;
	for (i = 0; i < BOOK_MAX; ++i) {
		const Book *b = &books[i];
		f32 dx, dy, dz;
		if (!b->used) continue;
		dx = b->x + 0.5f - player_x;
		dy = b->y + 0.5f - player_y;
		dz = b->z + 0.5f - player_z;
		if (dx * dx + dy * dy + dz * dz > BOOK_VIEW * BOOK_VIEW) continue;
		/* behind the eye: nothing of it shows */
		if (view_matrix[2][0] * b->x + view_matrix[2][1] * b->y + view_matrix[2][2] * b->z + view_matrix[2][3] > 2.0f) continue;
		if (!any) {
			if (!book_ready) {
				if (!sd_asset_open_tpl(&book_tpl, "enchant_book.tpl", NULL) || TPL_GetTexture(&book_tpl, 0, &book_tex) < 0) return;
				GX_InitTexObjFilterMode(&book_tex, GX_NEAR, GX_NEAR);
				book_ready = 1;
			}
			setup_mob_pipeline();
			GX_LoadTexObj(&book_tex, GX_TEXMAP0);
			any = 1;
		}
		draw_book(b);
	}
}
