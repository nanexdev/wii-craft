#include "signs.h"
#include "blockdata.h"
#include "blocks.h"
#include "container.h"
#include "font.h"
#include "gameplay.h"
#include "gui.h"
#include "items.h"
#include "keyboard.h"
#include "lighting.h"
#include "mob_models.h"
#include "mobs.h"
#include "sd_assets.h"
#include "state.h"
#include "world.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	s32 x, z;
	u8 y, used;
	char text[SIGN_LINES][SIGN_LINE_CHARS + 1];
} Sign;

static Sign signs[SIGN_MAX];
static Sign *editing;
static TPLFile sign_tpl;
static GXTexObj sign_tex;

int signs_load_textures(void)
{
	if (!sd_asset_open_tpl(&sign_tpl, "sign.tpl", NULL)) return 0;
	if (TPL_GetTexture(&sign_tpl, 0, &sign_tex) < 0) return 0;
	GX_InitTexObjFilterMode(&sign_tex, GX_NEAR, GX_NEAR);
	return 1;
}

void signs_reset(void)
{
	memset(signs, 0, sizeof signs);
	editing = NULL;
}

static Sign *find_sign(int x, int y, int z)
{
	int i;
	for (i = 0; i < SIGN_MAX; ++i)
		if (signs[i].used && signs[i].x == x && signs[i].z == z && signs[i].y == y) return &signs[i];
	return NULL;
}

void sign_placed(int x, int y, int z)
{
	Sign *s = find_sign(x, y, z);
	int i;
	for (i = 0; !s && i < SIGN_MAX; ++i)
		if (!signs[i].used) s = &signs[i];
	if (!s) {
		show_status("Too many signs in this world for another");
		return;
	}
	memset(s, 0, sizeof *s);
	s->x = x; s->y = (u8)y; s->z = z; s->used = 1;
	editing = s;
	keyboard_open(s->text[0], SIGN_LINES, sizeof s->text[0], SIGN_LINE_CHARS, SIGN_LINE_WIDTH);
	container_open(UI_SIGN, NULL);
}

void sign_removed(int x, int y, int z)
{
	Sign *s = find_sign(x, y, z);
	if (s) s->used = 0;
}

char (*sign_editing(void))[SIGN_LINE_CHARS + 1]
{
	return editing ? editing->text : NULL;
}

void sign_edit_close(void)
{
	editing = NULL;
}

void sign_editor_input(const InputState *in)
{
	if (!editing || keyboard_input(in)) close_inventory();
}

/* One box of ModelSign in its own pixels, set at the sign's scale of two thirds: across is along the board, up from the ground and out of its front, from centre. */
static void draw_box(const f32 centre[3], f32 sin_a, f32 cos_a, const f32 lo[3], const int size[3], int u, int v, GXColor light)
{
	const f32 px = (2.0f / 3.0f) / 16.0f;
	f32 world[8][3];
	int c, face, i;
	for (c = 0; c < 8; ++c) {
		f32 across = (lo[0] + ((c & 1) ? size[0] : 0)) * px;
		f32 up = (lo[1] - ((c & 2) ? size[1] : 0)) * px; /* the box runs down from lo, as model space does */
		f32 out = (lo[2] - ((c & 4) ? size[2] : 0)) * px;
		world[c][0] = centre[0] + cos_a * across + sin_a * out;
		world[c][1] = centre[1] + up;
		world[c][2] = centre[2] - sin_a * across + cos_a * out;
	}
	GX_Begin(GX_QUADS, GX_VTXFMT6, 24);
	for (face = 0; face < 6; ++face) {
		static const f32 shade[6] = { 0.6f, 0.6f, 1.0f, 0.5f, 0.8f, 0.8f };
		f32 uv[4][2];
		GXColor colour;
		colour.r = (u8)(light.r * shade[face]);
		colour.g = (u8)(light.g * shade[face]);
		colour.b = (u8)(light.b * shade[face]);
		colour.a = (u8)(light.a * shade[face]);
		model_box_uv(u, v, size[0], size[1], size[2], face, 64.0f, 32.0f, uv);
		for (i = 0; i < 4; ++i) {
			int corner = model_box_corners[face][i];
			GX_Position3f32(world[corner][0], world[corner][1], world[corner][2]);
			GX_Color4u8(colour.r, colour.g, colour.b, colour.a);
			GX_TexCoord2f32(uv[i][0], uv[i][1]);
		}
	}
	GX_End();
}

/* The sign's place in the world: the point on the ground under the middle of the board, and the direction its front faces. Returns 0 when the cell no longer holds a sign or it is out of sight range. */
static int sign_pose(const Sign *s, f32 centre[3], f32 *sin_a, f32 *cos_a, int *standing)
{
	int block;
	f32 dx = (f32)s->x + 0.5f - player_x, dz = (f32)s->z + 0.5f - player_z;
	if (!s->used || dx * dx + dz * dz > MOB_DRAW_RANGE * MOB_DRAW_RANGE) return 0;
	block = block_at(s->x, s->y, s->z);
	if (block != BLOCK_SIGN_STANDING && block != BLOCK_SIGN_WALL) return 0;
	*standing = block == BLOCK_SIGN_STANDING;
	centre[0] = (f32)s->x + 0.5f;
	centre[1] = (f32)s->y + 0.5f;
	centre[2] = (f32)s->z + 0.5f;
	if (*standing) {
		f32 a = (f32)(bdata_get(s->x, s->y, s->z) & 15) * (6.28318531f / 16.0f);
		*sin_a = sinf(a);
		*cos_a = cosf(a);
	} else {
		int side = bdata_get(s->x, s->y, s->z) & 3;
		*sin_a = (f32)-wall_dx[side];
		*cos_a = (f32)-wall_dz[side];
		/* TileEntitySignRenderer moves a wall sign down and back against its block */
		centre[0] -= *sin_a * 0.4375f;
		centre[2] -= *cos_a * 0.4375f;
		centre[1] -= 0.3125f;
	}
	return 1;
}

void signs_draw(void)
{
	static const f32 board_lo[3] = { -12.0f, 14.0f, 1.0f }, stick_lo[3] = { -1.0f, 2.0f, 1.0f };
	static const int board_size[3] = { 24, 12, 2 }, stick_size[3] = { 2, 14, 2 };
	f32 centre[3], sin_a, cos_a;
	int i, line, standing, drawn = 0;
	for (i = 0; i < SIGN_MAX; ++i) {
		GXColor light;
		if (!sign_pose(&signs[i], centre, &sin_a, &cos_a, &standing)) continue;
		if (!drawn) {
			setup_mob_pipeline();
			GX_LoadTexObj(&sign_tex, GX_TEXMAP0);
			drawn = 1;
		}
		light = light_color_at(signs[i].x, signs[i].y, signs[i].z);
		draw_box(centre, sin_a, cos_a, board_lo, board_size, 0, 0, light);
		if (standing) draw_box(centre, sin_a, cos_a, stick_lo, stick_size, 0, 14, light);
	}
	if (!drawn) return;
	gui_world_text_begin();
	for (i = 0; i < SIGN_MAX; ++i) {
		/* text in black, 1/96 block a font pixel, just in front of the board, four lines ten pixels apart */
		const f32 px = (2.0f / 3.0f) * 0.015625f;
		if (!sign_pose(&signs[i], centre, &sin_a, &cos_a, &standing)) continue;
		for (line = 0; line < SIGN_LINES; ++line) {
			f32 origin[3], right[3] = { cos_a * px, 0.0f, -sin_a * px }, down[3] = { 0.0f, -px, 0.0f };
			f32 half = (f32)font_text_width(signs[i].text[line]) * 0.5f;
			origin[0] = centre[0] + sin_a * 0.047f - right[0] * half;
			origin[1] = centre[1] + 1.0f / 3.0f - (f32)(line * 10 - 20) * px;
			origin[2] = centre[2] + cos_a * 0.047f - right[2] * half;
			gui_world_text(signs[i].text[line], origin, right, down);
		}
	}
	gui_world_text_end();
}

typedef struct {
	s32 x, z;
	u8 y;
	char text[SIGN_LINES][SIGN_LINE_CHARS + 1];
} SignRecord;

u8 *signs_pack(u32 *bytes)
{
	SignRecord *out = calloc(SIGN_MAX, sizeof *out);
	int i, n = 0;
	*bytes = 0;
	if (!out) return NULL;
	for (i = 0; i < SIGN_MAX; ++i) {
		if (!signs[i].used) continue;
		out[n].x = signs[i].x; out[n].z = signs[i].z; out[n].y = signs[i].y;
		memcpy(out[n].text, signs[i].text, sizeof out[n].text);
		++n;
	}
	*bytes = (u32)n * sizeof *out;
	return (u8 *)out;
}

void signs_unpack(const u8 *data, u32 bytes)
{
	int i, line, n = (int)(bytes / sizeof(SignRecord));
	if (n > SIGN_MAX) n = SIGN_MAX;
	for (i = 0; i < n; ++i) {
		SignRecord r;
		memcpy(&r, data + i * sizeof r, sizeof r);
		signs[i].x = r.x; signs[i].z = r.z; signs[i].y = r.y; signs[i].used = 1;
		memcpy(signs[i].text, r.text, sizeof r.text);
		for (line = 0; line < SIGN_LINES; ++line) signs[i].text[line][SIGN_LINE_CHARS] = 0;
	}
}
