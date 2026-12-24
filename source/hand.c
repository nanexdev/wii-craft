#include "fishing.h"
#include "hand.h"
#include "blocks.h"
#include "arrows.h"
#include "flat_item.h"
#include "gameplay.h"
#include "items.h"
#include "lighting.h"
#include "mesh.h"
#include "player_view.h"
#include "state.h"
#include "world.h"
#include "worldgen.h"
#include <string.h>

/* Share of the camera walk bob that the hand follows. */
#define HAND_BOB_SCALE 0.5f

/* Idle roll of the ModelBiped right arm, 0.1 rad. */
#define ARM_IDLE_ROLL_DEG (0.1f * 180.0f / PI)

/* Vanilla swing lasts 6 ticks, and a new one may start once 3 have passed. */
#define HAND_SWING_TICKS 6.0f
#define HAND_SWING_RESTART_TICKS 3.0f

/* Vanilla equip moves 0.4 per tick, and the shown item is swapped below 0.1. */
#define HAND_EQUIP_SPEED 0.4f
#define HAND_EQUIP_SWAP 0.1f

static int swing_active;
static f32 swing_ticks;
/* Swing progress 0..1, 0 when idle. */
static f32 swing_progress;
/* 0 when the item is lowered, 1 when raised. */
static f32 equip_progress;
/* Slot and item shown in the hand, which lag the hotbar selection during an equip. */
static int equip_slot = -1;
static int equip_item = BLOCK_AIR;

/* Texture rectangle of the box face in the skin, as (u, v, w, h) in texels. Face order matches blocks.h. */
static const u8 arm_skin_rects[6][4] = {
	{ 48, 16, 4, 4 },
	{ 44, 16, 4, 4 },
	{ 52, 20, 4, 12 },
	{ 44, 20, 4, 12 },
	{ 40, 20, 4, 12 },
	{ 48, 20, 4, 12 }
};

/* Normalised texture rectangle of one face. */
typedef struct {
	f32 u0, u1, v0, v1;
} UvRect;

/* Hand transform: a matrix from hand-local model units to view space, built like the GL matrix stack in vanilla. */
typedef struct {
	Mtx m;
} HandFrame;

/* Rotation axes for frame_rotate. */
enum { ROT_X, ROT_Y, ROT_Z };

/* Post-multiplies the frame by t, the same as one glTranslatef, glRotatef or glScalef call. */
static void frame_apply(HandFrame *frame, const Mtx t)
{
	Mtx r;
	guMtxConcat(frame->m, t, r);
	guMtxCopy(r, frame->m);
}

static void frame_translate(HandFrame *frame, f32 x, f32 y, f32 z)
{
	Mtx t;
	guMtxTrans(t, x, y, z);
	frame_apply(frame, t);
}

static void frame_scale(HandFrame *frame, f32 s)
{
	Mtx t;
	guMtxScale(t, s, s, s);
	frame_apply(frame, t);
}

static void frame_scale3(HandFrame *frame, f32 x, f32 y, f32 z)
{
	Mtx t;
	guMtxScale(t, x, y, z);
	frame_apply(frame, t);
}

/* Right-handed rotation by deg about ROT_X, ROT_Y or ROT_Z, as glRotatef. */
static void frame_rotate(HandFrame *frame, f32 deg, int axis)
{
	Mtx t;
	f32 rad = deg * (PI / 180.0f);
	f32 c = cosf(rad), s = sinf(rad);
	guMtxIdentity(t);
	if (axis == ROT_X) {
		t[1][1] = c;
		t[1][2] = -s;
		t[2][1] = s;
		t[2][2] = c;
	} else if (axis == ROT_Y) {
		t[0][0] = c;
		t[0][2] = s;
		t[2][0] = -s;
		t[2][2] = c;
	} else {
		t[0][0] = c;
		t[0][1] = -s;
		t[1][0] = s;
		t[1][1] = c;
	}
	frame_apply(frame, t);
}

/* True for blocks drawn as 3D boxes; sprites use the flat frame. */
static int is_3d_held(int block)
{
	return !block_item_flat(block) && (is_model(block) || is_solid(block) || is_partial(block));
}

/* Camera walk sway for the whole hand pass, as vanilla setupViewBobbing, at HAND_BOB_SCALE. */
static void frame_begin(HandFrame *frame)
{
	guMtxIdentity(frame->m);
	frame_translate(frame, view_bob_side * HAND_BOB_SCALE, view_bob_dip * HAND_BOB_SCALE, 0.0f);
	frame_rotate(frame, view_bob_roll * HAND_BOB_SCALE * (180.0f / PI), ROT_Z);
	frame_rotate(frame, view_bob_tilt * HAND_BOB_SCALE * (180.0f / PI), ROT_X);
}

/* Maps a hand-local point to view space. */
static void frame_point(const HandFrame *frame, const f32 p[3], f32 out[3])
{
	int r;
	for (r = 0; r < 3; ++r)
		out[r] = frame->m[r][0] * p[0] + frame->m[r][1] * p[1] + frame->m[r][2] * p[2] + frame->m[r][3];
}

/* Vanilla swing offset of a held item, from swing progress. */
static void held_swing_translate(HandFrame *frame)
{
	f32 s = swing_progress;
	f32 root = sqrtf(s);
	frame_translate(frame, -sinf(root * PI) * 0.4f, sinf(root * PI * 2.0f) * 0.2f, -sinf(s * PI) * 0.2f);
}

/* Vanilla swing rotation of a held item. */
static void held_swing_rotate(HandFrame *frame)
{
	f32 s = swing_progress;
	f32 root = sinf(sqrtf(s) * PI);
	frame_rotate(frame, -sinf(s * s * PI) * 20.0f, ROT_Y);
	frame_rotate(frame, -root * 20.0f, ROT_Z);
	frame_rotate(frame, -root * 80.0f, ROT_X);
}

/* Vanilla swing offset of the empty-hand arm. */
static void arm_swing_translate(HandFrame *frame)
{
	f32 s = swing_progress;
	f32 root = sqrtf(s);
	frame_translate(frame, -sinf(root * PI) * 0.3f, sinf(root * PI * 2.0f) * 0.4f, -sinf(s * PI) * 0.4f);
}

/* Vanilla swing rotation of the empty-hand arm. */
static void arm_swing_rotate(HandFrame *frame)
{
	f32 s = swing_progress;
	frame_rotate(frame, sinf(sqrtf(s) * PI) * 70.0f, ROT_Y);
	frame_rotate(frame, -sinf(s * s * PI) * 20.0f, ROT_Z);
}

/* Height the base pose drops while the item is lowered. */
static f32 equip_drop(void)
{
	return (1.0f - equip_progress) * 0.6f;
}

/* Right arm of the empty hand, as vanilla renderPlayerArm: the ModelBiped arm pivot and idle roll. */
static void arm_frame(HandFrame *frame)
{
	frame_begin(frame);
	arm_swing_translate(frame);
	frame_translate(frame, 0.64f, -0.6f - equip_drop(), -0.72f);
	frame_rotate(frame, 45.0f, ROT_Y);
	arm_swing_rotate(frame);
	frame_translate(frame, -1.0f, 3.6f, 3.5f);
	frame_rotate(frame, 120.0f, ROT_Z);
	frame_rotate(frame, 200.0f, ROT_X);
	frame_rotate(frame, -135.0f, ROT_Y);
	frame_translate(frame, 5.6f, 0.0f, 0.0f);
	frame_translate(frame, -5.0f / 16.0f, 2.0f / 16.0f, 0.0f);
	frame_rotate(frame, ARM_IDLE_ROLL_DEG, ROT_Z);
}

/* Vanilla shouldRotateAroundWhenRendering items: fishing rod and carrot on a stick. */
static int is_turned_item(int item)
{
	const char *texture;
	if (is_block_item(item))
		return 0;
	texture = item_def(item)->texture;
	return strstr(texture, "fishing_rod") != NULL || strstr(texture, "carrot_on_a_stick") != NULL;
}

/* Held item in the right hand, as vanilla renderItemInFirstPerson. */
static void held_frame(HandFrame *frame, int turn)
{
	f32 elapsed = eating_ticks();
	frame_begin(frame);
	if (elapsed > 0.0f) {
		/* ItemRenderer.renderItemInFirstPerson while eating or drinking: this replaces the swing offset and comes before the move into the hand and the scale, so it works at full size. The item bobs once a fifth of the meal is gone and, by a cubed-three-times ease, rises toward the mouth turning about all three axes. */
		f32 left = 33.0f - elapsed, done = 1.0f - left / 32.0f, g = 1.0f - done, c;
		g = g * g * g; g = g * g * g; g = g * g * g;
		c = 1.0f - g;
		frame_translate(frame, 0.0f, fabsf(cosf(left / 4.0f * 3.14159265f) * 0.1f) * (done > 0.2f ? 1.0f : 0.0f), 0.0f);
		frame_translate(frame, c * 0.6f, -c * 0.5f, 0.0f);
		frame_rotate(frame, c * 90.0f, ROT_Y);
		frame_rotate(frame, c * 10.0f, ROT_X);
		frame_rotate(frame, c * 30.0f, ROT_Z);
	} else {
		held_swing_translate(frame);
	}
	frame_translate(frame, 0.56f, -0.52f - equip_drop(), -0.72f);
	frame_rotate(frame, 45.0f, ROT_Y);
	held_swing_rotate(frame);
	frame_scale(frame, 0.4f);
	if (turn)
		frame_rotate(frame, 180.0f, ROT_Y);
}

/* Flat item or sprite, as vanilla renderItemIn2D: 1.5 times the 0.4 scale, turned in the hand. */
static void held_flat_frame(HandFrame *frame)
{
	frame_translate(frame, 0.0f, -0.3f, 0.0f);
	frame_scale(frame, 1.5f);
	frame_rotate(frame, 50.0f, ROT_Y);
	frame_rotate(frame, 335.0f, ROT_Z);
	frame_translate(frame, -0.9375f, -0.0625f, 0.0f);
}

/* ItemBow pose while the string is pulled, from renderItemInFirstPerson: the item tilts toward the eye, wobbles and stretches along its length with the draw share. */
static void bow_draw_pose(HandFrame *frame)
{
	f32 used = bow_charge() - 1.0f; /* ticks drawn, the vanilla count minus one plus the frame share */
	f32 f = used / 20.0f;
	f = (f * f + f * 2.0f) / 3.0f;
	if (f > 1.0f) f = 1.0f;
	frame_rotate(frame, -18.0f, ROT_Z);
	frame_rotate(frame, -12.0f, ROT_Y);
	frame_rotate(frame, -8.0f, ROT_X);
	frame_translate(frame, -0.9f, 0.2f, 0.0f);
	if (f > 0.1f) frame_translate(frame, 0.0f, sinf((used - 0.1f) * 1.3f) * 0.01f * (f - 0.1f), 0.0f);
	frame_translate(frame, 0.0f, 0.0f, f * 0.1f);
	frame_rotate(frame, -335.0f, ROT_Z);
	frame_rotate(frame, -50.0f, ROT_Y);
	frame_translate(frame, 0.0f, 0.5f, 0.0f);
	frame_scale3(frame, 1.0f, 1.0f, 1.0f + f * 0.2f);
	frame_translate(frame, 0.0f, -0.5f, 0.0f);
	frame_rotate(frame, 50.0f, ROT_Y);
	frame_rotate(frame, 335.0f, ROT_Z);
}

/* Held item pose, as vanilla renderItemInFirstPerson. */
static void held_pose(HandFrame *frame, int item)
{
	if (is_block_item(item) && is_3d_held(item)) {
		held_frame(frame, 0);
		frame_rotate(frame, 90.0f, ROT_Y);
		frame_translate(frame, -0.5f, -0.5f, -0.5f);
	} else {
		held_frame(frame, is_turned_item(item));
		if (item >= ITEM_BOW_PULLING_0 && item <= ITEM_BOW_PULLING_2) bow_draw_pose(frame);
		if (player_blocking()) {
			/* ItemRenderer.renderItemInFirstPerson, EnumAction.block */
			frame_translate(frame, -0.5f, 0.2f, 0.0f);
			frame_rotate(frame, 30.0f, ROT_Y);
			frame_rotate(frame, -80.0f, ROT_X);
			frame_rotate(frame, 60.0f, ROT_Y);
		}
		held_flat_frame(frame);
	}
}

/* Vertex format and TEV setup for textured, lit hand geometry, depth tested against the hand only. */
static void setup_hand_pipeline(void)
{
	Mtx identity;
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT6, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT6, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT6, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
	GX_SetNumChans(1);
	GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, 0, GX_DF_NONE, GX_AF_NONE);
	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	setup_lit_stages(0);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_SetZCompLoc(GX_TRUE);
	GX_SetCullMode(GX_CULL_NONE); /* each draw sets its own winding; the depth clear quad must not be culled */
	GX_SetFog(GX_FOG_NONE, 0.0f, 0.0f, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
	guMtxIdentity(identity);
	GX_LoadPosMtxImm(identity, GX_PNMTX0);
	GX_SetCurrentMtx(GX_PNMTX0);
}

/* Emits one face of a box as a quad, using the texture rectangle uv. */
static void draw_hand_face(const HandFrame *frame, const f32 lo[3], const f32 hi[3], int face, const UvRect *uv, GXColor colour)
{
	int i, k;
	GX_Begin(GX_QUADS, GX_VTXFMT6, 4);
	for (i = 0; i < 4; ++i) {
		f32 p[3], q[3];
		for (k = 0; k < 3; ++k)
			p[k] = box_face_corners[face][i][k] ? hi[k] : lo[k];
		frame_point(frame, p, q);
		GX_Position3f32(q[0], q[1], q[2]);
		GX_Color4u8(colour.r, colour.g, colour.b, colour.a);
		GX_TexCoord2f32(uv->u0 + box_face_tc[face][i][0] * (uv->u1 - uv->u0), uv->v0 + box_face_tc[face][i][1] * (uv->v1 - uv->v0));
	}
	GX_End();
}

/* Draws the right arm box with the player skin. */
static void draw_arm(const HandFrame *arm, GXColor light)
{
	static const f32 lo[3] = { -0.1875f, -0.125f, -0.125f };
	static const f32 hi[3] = { 0.0625f, 0.625f, 0.125f };
	int face;
	GX_SetCullMode(GX_CULL_FRONT);
	GX_LoadTexObj(&skin_texture, GX_TEXMAP0);
	for (face = 0; face < 6; ++face) {
		const u8 *rect = arm_skin_rects[face];
		UvRect uv;
		uv.u0 = rect[0] / 64.0f;
		uv.u1 = (rect[0] + rect[2]) / 64.0f;
		uv.v0 = rect[1] / 32.0f;
		uv.v1 = (rect[1] + rect[3]) / 32.0f;
		/* Side faces run from the box top at t = 0 in model y-down space, so flip v. */
		if (face >= 2) {
			f32 t = uv.v0;
			uv.v0 = uv.v1;
			uv.v1 = t;
		}
		draw_hand_face(arm, lo, hi, face, &uv, shade_colour(light, face_shades[face], 0xFFFFFF));
	}
}

/* Draws one face of a block box from the atlas, tinted when the layer is tinted. */
static void draw_block_face(const HandFrame *frame, const f32 lo[3], const f32 hi[3], int face, int tile, int tinted, const f32 st[4], GXColor colour)
{
	const AtlasGrid *grid = tinted ? &tint_grid : &block_grid;
	UvRect uv;
	GX_LoadTexObj(tinted ? &tint_texture : &block_atlas_texture, GX_TEXMAP0);
	uv.u0 = atlas_u(tile, st[0] / 16.0f, grid);
	uv.u1 = atlas_u(tile, st[1] / 16.0f, grid);
	uv.v0 = atlas_v(tile, st[2] / 16.0f, grid);
	uv.v1 = atlas_v(tile, st[3] / 16.0f, grid);
	draw_hand_face(frame, lo, hi, face, &uv, colour);
}

/* Draws a box of a block: a model box when box is set, otherwise the full cube with its layers. */
static void draw_block_box(const HandFrame *frame, const f32 lo[3], const f32 hi[3], int block, const ModelBox *box, GXColor light)
{
	int face;
	GX_SetCullMode(GX_CULL_FRONT);
	for (face = 0; face < 6; ++face) {
		f32 st[4] = { 0.0f, 16.0f, 0.0f, 16.0f };
		int tile, tinted = 0, layer = LAYER_OPAQUE;
		u32 rgb = 0xFFFFFF;
		if (box) {
			model_face_texels(lo, hi, face, box->flip, st);
			tile = model_face_tile(box, face);
		} else {
			while (layer < LAYER_VINE && !face_in_layer(block, face, layer))
				++layer;
			tile = layer_tile(block, face, layer);
			tinted = is_tinted_layer(layer);
		}
		if (tinted)
			rgb = biome_tint(BIOME_PLAINS, tint_kind(block));
		draw_block_face(frame, lo, hi, face, tile, tinted, st, shade_colour(light, face_shades[face], rgb));
	}
}

/* Maps a hand-local flat item point to view space. */
static void hand_flat_point(const void *frame, const f32 in[3], f32 out[3])
{
	frame_point((const HandFrame *)frame, in, out);
}

/* Draws a flat block sprite or non-block item as vanilla renderItemIn2D, through the shared flat item emitter. */
static void draw_held_flat(const HandFrame *frame, int item, GXColor light)
{
	FlatItem src;
	const ItemStack *held = &inventory[hotbar_selection];
	int real = held->count && held->item == equip_item; /* the drawn item can be a bow or rod frame of the held one */
	flat_item_source(&src, item, light);
	flat_item_stack(&src, real ? equip_item : item, real ? held->wear : 0, real ? held->tag : 0, real ? held->ench : NULL, GX_VTXFMT6, hand_flat_point, frame, 1);
}

/* Draws a held block as a 3D model, cube, or flat sprite. */
static void draw_held_block(const HandFrame *frame, int block, GXColor light)
{
	static const f32 cube_lo[3] = { 0.0f, 0.0f, 0.0f };
	static const f32 cube_hi[3] = { 1.0f, 1.0f, 1.0f };
	ModelBox boxes[FENCE_MAX_BOXES];
	int count = is_3d_held(block) ? block_item_boxes(block, boxes) : 0, i;
	if (count) {
		for (i = 0; i < count; ++i) {
			f32 lo[3], hi[3];
			model_bounds(block, &boxes[i], lo, hi);
			draw_block_box(frame, lo, hi, block, &boxes[i], light);
		}
	} else if (is_3d_held(block)) {
		draw_block_box(frame, cube_lo, cube_hi, block, NULL, light);
	} else {
		draw_held_flat(frame, block, light);
	}
}

/* Held block or item id, or BLOCK_AIR when the hotbar slot is empty. */
static int held_key(void)
{
	const ItemStack *stack = &inventory[hotbar_selection];
	return stack->count ? stack->item : BLOCK_AIR;
}

/* Starts a swing as vanilla swingItem: a running swing restarts only once half of it has passed. */
void hand_swing(void)
{
	if (swing_active && swing_ticks < HAND_SWING_RESTART_TICKS) return;
	swing_active = 1;
	swing_ticks = 0.0f;
}

/* Advances the swing and equip animations by ticks of simulation. Call once per frame. */
void hand_update(f32 ticks)
{
	int same = equip_slot == hotbar_selection && equip_item == held_key();
	f32 step = (same ? 1.0f : 0.0f) - equip_progress;
	f32 limit = HAND_EQUIP_SPEED * ticks;
	if (step > limit) step = limit;
	if (step < -limit) step = -limit;
	equip_progress += step;
	if (equip_progress < HAND_EQUIP_SWAP) {
		equip_slot = hotbar_selection;
		equip_item = held_key();
	}
	if (swing_active) {
		swing_ticks += ticks;
		if (swing_ticks >= HAND_SWING_TICKS) swing_active = 0;
	}
	swing_progress = swing_active ? swing_ticks / HAND_SWING_TICKS : 0.0f;
}

/* Writes the far plane into depth, so world geometry cannot occlude the hand, nor, with the whole view cleared, the flames. */
static void clear_hand_depth(int whole)
{
	static const f32 corners[4][2] = { { -1.5f, -1.5f }, { 1.5f, -1.5f }, { 1.5f, 1.5f }, { -1.5f, 1.5f } }; /* of the distance, wider than any view */
	const f32 z = -PROJECTION_FAR * 0.999f;
	/* Held items and the arm sit in the lower right, so the clear only fills that region. */
	u32 x0 = viewport_x + (whole ? 0 : viewport_width * 3 / 10);
	u32 y0 = viewport_y + (whole ? 0 : viewport_height * 3 / 10);
	int i;
	GX_SetScissor(x0, y0, viewport_x + viewport_width - x0, viewport_y + viewport_height - y0);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetZMode(GX_TRUE, GX_ALWAYS, GX_TRUE);
	GX_SetColorUpdate(GX_FALSE);
	GX_Begin(GX_QUADS, GX_VTXFMT6, 4);
	for (i = 0; i < 4; ++i) {
		GX_Position3f32(corners[i][0] * PROJECTION_FAR, corners[i][1] * PROJECTION_FAR, z);
		GX_Color4u8(0, 0, 0, 0);
		GX_TexCoord2f32(0.0f, 0.0f);
	}
	GX_End();
	GX_SetColorUpdate(GX_TRUE);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	GX_SetScissor(viewport_x, viewport_y, viewport_width, viewport_height);
}

void hand_rod_tip(f32 out[3])
{
	/* the top corner texel of fishing_rod_cast; a flat item's own x and y run against the texture's */
	static const f32 tip[3] = { 1.0f - 14.0f / 16.0f, 1.0f - 2.0f / 16.0f, -0.03125f };
	HandFrame frame;
	held_pose(&frame, ITEM_FISHING_ROD_CAST);
	frame_point(&frame, tip, out);
}

/* Draws the arm when the hand is empty, otherwise the held item in its place, as vanilla renderItemInFirstPerson. The pipeline and the cleared depth are the caller's. */
static void draw_hand(void)
{
	GXColor light = light_color_at(floor_to_int(player_x), floor_to_int(player_y), floor_to_int(player_z));
	int item = equip_item;
	HandFrame frame;
	/* EntityPlayer.getItemIcon: the bow frame follows the ticks drawn, 1 to 13, 14 to 17, then 18 on. */
	if (item == ITEM_BOW && bow_charge() > 0.0f) {
		f32 drawn = bow_charge();
		item = drawn >= 18.0f ? ITEM_BOW_PULLING_2 : drawn > 13.0f ? ITEM_BOW_PULLING_1 : ITEM_BOW_PULLING_0;
	}
	if (item == ITEM_FISHING_ROD && fishing_active()) item = ITEM_FISHING_ROD_CAST;
	if (item == BLOCK_AIR) {
		arm_frame(&frame);
		draw_arm(&frame, light);
	} else {
		held_pose(&frame, item);
		if (is_block_item(item) && is_3d_held(item)) draw_held_block(&frame, item, light);
		else draw_held_flat(&frame, item, light);
	}
}

/* ItemRenderer.renderFireInFirstPerson: two panes a block wide, half a block before the eyes, set 0.24 to either side and 0.3 down and turned ten degrees inwards.
 * Both carry fire_layer_1 mirrored, at full brightness and nine tenths opaque. They test and write depth, so a pane hides what of the other lies behind it,
 * the clear texels too, and the hand can reach through. The view is the hand's, 70 degrees whatever the world has, and does not bob. */
static void draw_fire_in_view(void)
{
	const u32 frame = (u32)(ticks_to_millisecs(gettime()) / 50u) % 32u;
	const f32 turn_cos = cosf(10.0f * PI / 180.0f), turn_sin = sinf(10.0f * PI / 180.0f);
	const f32 v0 = ((f32)frame + 0.01f) / 32.0f, v1 = ((f32)frame + 0.99f) / 32.0f;
	Mtx44 projection;
	int side, k;
	setup_hand_pipeline(); /* an enchanted item leaves its glint's */
	guPerspective(projection, 70.0f, display_aspect, PROJECTION_NEAR, PROJECTION_FAR);
	GX_LoadProjectionMtx(projection, GX_PERSPECTIVE);
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
	GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
	GX_LoadTexObj(&fire_texture, GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT6, 8);
	for (side = 1; side >= -1; side -= 2) {
		for (k = 0; k < 4; ++k) {
			const f32 x = k == 1 || k == 2 ? 0.5f : -0.5f, y = k >= 2 ? 0.5f : -0.5f, z = -0.5f;
			/* the right pane first, turned by minus ten degrees about the upright */
			GX_Position3f32(x * turn_cos - z * turn_sin * (f32)side + 0.24f * (f32)side, y - 0.3f, x * turn_sin * (f32)side + z * turn_cos);
			GX_Color4u8(255, 255, 255, 230);
			GX_TexCoord2f32(x < 0.0f ? 0.998f : 0.502f, y < 0.0f ? v1 : v0); /* the right half of the strip is fire_layer_1 */
		}
	}
	GX_End();
	GX_LoadProjectionMtx(projection_matrix, GX_PERSPECTIVE);
}

/* EntityRenderer.renderHand: nothing of this from outside or in bed. */
void draw_first_person_view(int with_hand)
{
	const int burning = player_burn_ticks > 0.0f;
	if (spectator_mode || view_mode != VIEW_FIRST || player_sleeping() || (!with_hand && !burning)) return;
	setup_hand_pipeline();
	clear_hand_depth(burning);
	if (with_hand) draw_hand();
	if (burning) draw_fire_in_view();
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_TRUE);
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

f32 hand_swing_amount(void) { return swing_active ? swing_progress : 0.0f; }
