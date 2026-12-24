/* The ender dragon, the end crystal, the healing beam and the wither's skulls as RenderDragon, ModelDragon, ModelEnderCrystal and RenderWitherSkull of 1.7.10 draw them.
 * Included by mob_models.c. Positions come out of a ModelXf in blocks, chained the way the game chains its matrices. */

#define BOSS_RAD (MOB_PI / 180.0f)
#define DRAGON_BOXES 65 /* head and jaw, five neck and twelve tail segments, body, both wings and four legs */

/* The boxes of ModelDragon, each about its own rotation point. */
static const MobPart dragon_boxes[] = {
	/* 0: head: upper lip, upper head, and a scale and nostril a side */
	{ {0}, {-6, -1, -24}, {12, 5, 16}, {176, 44} },
	{ {0}, {-8, -8, -10}, {16, 16, 16}, {112, 30} },
	{ {0}, {-5, -12, -4}, {2, 4, 6}, {0, 0}, 0, 0, 0, 0.0f, {0}, 1 },
	{ {0}, {-5, -3, -22}, {2, 2, 4}, {112, 0}, 0, 0, 0, 0.0f, {0}, 1 },
	{ {0}, {3, -12, -4}, {2, 4, 6}, {0, 0} },
	{ {0}, {3, -3, -22}, {2, 2, 4}, {112, 0} },
	/* 6: jaw */
	{ {0}, {-6, 0, -16}, {12, 4, 16}, {176, 65} },
	/* 7: a segment of neck or tail and its scale */
	{ {0}, {-5, -5, -5}, {10, 10, 10}, {192, 104} },
	{ {0}, {-1, -9, -3}, {2, 4, 6}, {48, 0} },
	/* 9: body and its three scales */
	{ {0}, {-12, 0, -16}, {24, 24, 64}, {0, 0} },
	{ {0}, {-1, -6, -10}, {2, 6, 12}, {220, 53} },
	{ {0}, {-1, -6, 10}, {2, 6, 12}, {220, 53} },
	{ {0}, {-1, -6, 30}, {2, 6, 12}, {220, 53} },
	/* 13: wing bone and skin, then the tip's */
	{ {0}, {-56, -4, -4}, {56, 8, 8}, {112, 88} },
	{ {0}, {-56, 0, 2}, {56, 0, 56}, {-56, 88} },
	{ {0}, {-56, -2, -2}, {56, 4, 4}, {112, 136} },
	{ {0}, {-56, 0, 2}, {56, 0, 56}, {-56, 144} },
	/* 17: front leg, its tip and foot */
	{ {0}, {-4, -4, -4}, {8, 24, 8}, {112, 104} },
	{ {0}, {-3, -1, -3}, {6, 24, 6}, {226, 138} },
	{ {0}, {-4, 0, -12}, {8, 4, 16}, {144, 104} },
	/* 20: rear leg, its tip and foot */
	{ {0}, {-8, -4, -8}, {16, 32, 16}, {0, 0} },
	{ {0}, {-6, -2, 0}, {12, 32, 12}, {196, 0} },
	{ {0}, {-9, 0, -20}, {18, 6, 24}, {112, 0} },
};

static const MobPart crystal_boxes[3] = {
	{ {0}, {-6, 0, -6}, {12, 4, 12}, {0, 16} }, /* base */
	{ {0}, {-4, -4, -4}, {8, 8, 8}, {0, 0} }, /* glass */
	{ {0}, {-4, -4, -4}, {8, 8, 8}, {32, 0} }, /* cube */
};

static const MobPart skull_box = { {0}, {-4, -8, -4}, {8, 8, 8}, {0, 35} };

/* The six faces of one box through xf. */
static void boss_box(const ModelXf *xf, const MobPart *p, f32 tex_w, f32 tex_h, const GXColor colours[6])
{
	f32 world[8][3];
	int c, k, face, i;
	for (c = 0; c < 8; ++c) {
		f32 v[3];
		v[0] = (f32)(p->min[0] + ((((c & 1) != 0) != (p->mirror != 0)) ? p->size[0] : 0)) * MOB_UNIT;
		v[1] = (f32)(p->min[1] + ((c & 2) ? p->size[1] : 0)) * MOB_UNIT;
		v[2] = (f32)(p->min[2] + ((c & 4) ? p->size[2] : 0)) * MOB_UNIT;
		for (k = 0; k < 3; ++k) world[c][k] = xf->r[k][0] * v[0] + xf->r[k][1] * v[1] + xf->r[k][2] * v[2] + xf->t[k];
	}
	for (face = 0; face < 6; ++face) {
		f32 uv[4][2];
		part_face_uv(p, face, tex_w, tex_h, uv);
		for (i = 0; i < 4; ++i) {
			int corner = model_box_corners[face][i];
			world_vertex(world[corner][0], world[corner][1], world[corner][2]);
			GX_Color4u8(colours[face].r, colours[face].g, colours[face].b, colours[face].a);
			GX_TexCoord2f32(uv[i][0], uv[i][1]);
		}
	}
}

/* ModelRenderer's own transform: to the rotation point (in model pixels), then Z, Y and X. */
static ModelXf boss_joint(const ModelXf *from, f32 px, f32 py, f32 pz, f32 rx, f32 ry, f32 rz)
{
	ModelXf x = *from;
	xf_translate(&x, px * MOB_UNIT, py * MOB_UNIT, pz * MOB_UNIT);
	if (rz != 0.0f) xf_rotate(&x, 2, rz);
	if (ry != 0.0f) xf_rotate(&x, 1, ry);
	if (rx != 0.0f) xf_rotate(&x, 0, rx);
	return x;
}

static void boss_boxes(const ModelXf *x, int first, int count, const GXColor colours[6])
{
	int i;
	for (i = first; i < first + count; ++i) boss_box(x, &dragon_boxes[i], 256.0f, 256.0f, colours);
}

static f32 boss_wrap_deg(f32 deg)
{
	while (deg >= 180.0f) deg -= 360.0f;
	while (deg < -180.0f) deg += 360.0f;
	return deg;
}

/* ModelDragon.render. With head_only, the seven boxes the eyes are on. */
static void dragon_model(const Mob *m, const GXColor colours[6], int head_only)
{
	const MobBoss *b = mobs_boss_state(m);
	f32 part = m->dying ? 0.0f : 1.0f - fminf(b->clock, 1.0f);
	f32 a = b->anim_prev + (b->anim - b->anim_prev) * part, turn = a * MOB_TWO_PI;
	f32 bob, jaw, roll, mid, x, y, z, off5[2], off6[2], off7[2], off10[2], at[2], rx = 0.0f, ry, rz, wave;
	ModelXf root, neck, body;
	int i, side;
	mobs_dragon_trail(m, 5, off5);
	mobs_dragon_trail(m, 6, off6);
	mobs_dragon_trail(m, 7, off7);
	mobs_dragon_trail(m, 10, off10);
	jaw = (sinf(turn) + 1.0f) * 0.2f;
	bob = sinf(turn - 1.0f) + 1.0f;
	bob = (bob * bob + bob * 2.0f) * 0.05f;
	/* RenderDragon.rotateCorpse, then RendererLivingEntity's flip and lift, then the model's own bob */
	xf_identity(&root);
	xf_translate(&root, m->x, m->y, m->z);
	xf_rotate(&root, 1, -off7[0] * BOSS_RAD);
	xf_rotate(&root, 0, (off5[1] - off10[1]) * 10.0f * BOSS_RAD);
	xf_translate(&root, 0.0f, 0.0f, 1.0f);
	xf_scale(&root, -1.0f, -1.0f, 1.0f);
	xf_translate(&root, 0.0f, -24.0f * MOB_UNIT - 1.0f / 128.0f, 0.0f);
	xf_translate(&root, 0.0f, bob - 2.0f, -3.0f);
	xf_rotate(&root, 0, bob * 2.0f * BOSS_RAD);
	roll = boss_wrap_deg(off5[0] - off10[0]);
	mid = boss_wrap_deg(off5[0] + roll / 2.0f);
	GX_Begin(GX_QUADS, GX_VTXFMT6, (head_only ? 7 : DRAGON_BOXES) * 24);
	/* the neck, each segment set on the end of the one before it along the path the dragon has flown */
	x = 0.0f; y = 20.0f; z = -12.0f;
	for (i = 0; i < 5; ++i) {
		mobs_dragon_trail(m, 5 - i, at);
		wave = cosf((f32)i * 0.45f + turn) * 0.15f;
		ry = boss_wrap_deg(at[0] - off6[0]) * BOSS_RAD * 1.5f;
		rx = wave + (at[1] - off6[1]) * BOSS_RAD * 1.5f * 5.0f;
		rz = -boss_wrap_deg(at[0] - mid) * BOSS_RAD * 1.5f;
		if (!head_only) {
			neck = boss_joint(&root, x, y, z, rx, ry, rz);
			boss_boxes(&neck, 7, 2, colours);
		}
		y += sinf(rx) * 10.0f;
		z -= cosf(ry) * cosf(rx) * 10.0f;
		x -= sinf(ry) * cosf(rx) * 10.0f;
	}
	mobs_dragon_trail(m, 0, at);
	neck = boss_joint(&root, x, y, z, 0.0f, boss_wrap_deg(at[0] - off6[0]) * BOSS_RAD, -boss_wrap_deg(at[0] - mid) * BOSS_RAD);
	boss_boxes(&neck, 0, 6, colours);
	body = boss_joint(&neck, 0.0f, 4.0f, -8.0f, jaw, 0.0f, 0.0f);
	boss_boxes(&body, 6, 1, colours);
	if (head_only) {
		GX_End();
		return;
	}
	/* body, wings and legs roll into a turn about a point a block up */
	body = root;
	xf_translate(&body, 0.0f, 1.0f, 0.0f);
	xf_rotate(&body, 2, -roll * 1.5f * BOSS_RAD);
	xf_translate(&body, 0.0f, -1.0f, 0.0f);
	neck = boss_joint(&body, 0.0f, 4.0f, 8.0f, 0.0f, 0.0f, 0.0f);
	boss_boxes(&neck, 9, 4, colours);
	for (side = 0; side < 2; ++side) {
		ModelXf half = body, one, two, three;
		if (side) xf_scale(&half, -1.0f, 1.0f, 1.0f);
		one = boss_joint(&half, -12.0f, 5.0f, 2.0f, 0.125f - cosf(turn) * 0.2f, 0.25f, (sinf(turn) + 0.125f) * 0.8f);
		boss_boxes(&one, 13, 2, colours);
		two = boss_joint(&one, -56.0f, 0.0f, 0.0f, 0.0f, 0.0f, -(sinf(turn + 2.0f) + 0.5f) * 0.75f);
		boss_boxes(&two, 15, 2, colours);
		one = boss_joint(&half, -12.0f, 20.0f, 2.0f, 1.3f + bob * 0.1f, 0.0f, 0.0f);
		boss_boxes(&one, 17, 1, colours);
		two = boss_joint(&one, 0.0f, 20.0f, -1.0f, -0.5f - bob * 0.1f, 0.0f, 0.0f);
		boss_boxes(&two, 18, 1, colours);
		three = boss_joint(&two, 0.0f, 23.0f, 0.0f, 0.75f + bob * 0.1f, 0.0f, 0.0f);
		boss_boxes(&three, 19, 1, colours);
		one = boss_joint(&half, -16.0f, 16.0f, 42.0f, 1.0f + bob * 0.1f, 0.0f, 0.0f);
		boss_boxes(&one, 20, 1, colours);
		two = boss_joint(&one, 0.0f, 32.0f, -4.0f, 0.5f + bob * 0.1f, 0.0f, 0.0f);
		boss_boxes(&two, 21, 1, colours);
		three = boss_joint(&two, 0.0f, 31.0f, 4.0f, 0.75f + bob * 0.1f, 0.0f, 0.0f);
		boss_boxes(&three, 22, 1, colours);
	}
	/* the tail, the same segment as the neck's */
	x = 0.0f; y = 10.0f; z = 60.0f;
	wave = 0.0f;
	mobs_dragon_trail(m, 11, off10);
	for (i = 0; i < 12; ++i) {
		mobs_dragon_trail(m, 12 + i, at);
		wave += sinf((f32)i * 0.45f + turn) * 0.05f;
		ry = (boss_wrap_deg(at[0] - off10[0]) * 1.5f + 180.0f) * BOSS_RAD;
		rx = wave + (at[1] - off10[1]) * BOSS_RAD * 1.5f * 5.0f;
		rz = boss_wrap_deg(at[0] - mid) * BOSS_RAD * 1.5f;
		neck = boss_joint(&root, x, y, z, rx, ry, rz);
		boss_boxes(&neck, 7, 2, colours);
		y += sinf(rx) * 10.0f;
		z -= cosf(ry) * cosf(rx) * 10.0f;
		x -= sinf(ry) * cosf(rx) * 10.0f;
	}
	GX_End();
}

/* RenderDragon: the eight sided beam from a crystal to the dragon it heals, black and pinched at the dragon. */
static void crystal_beam(const Mob *m, const Mob *crystal)
{
	f32 t = crystal->age, bob = sinf(t * 0.2f) / 2.0f + 0.5f, dx, dy, dz, flat, len, v0, v1;
	ModelXf xf;
	int i, k;
	bob = (bob * bob + bob) * 0.2f;
	dx = crystal->x - m->x;
	dy = bob + (crystal->y + 1.0f) - 1.0f - m->y;
	dz = crystal->z - m->z;
	flat = sqrtf(dx * dx + dz * dz);
	len = sqrtf(dx * dx + dy * dy + dz * dz);
	xf_identity(&xf);
	xf_translate(&xf, m->x, m->y + 2.0f, m->z);
	xf_rotate(&xf, 1, -atan2f(dz, dx) - MOB_HALF_PI);
	xf_rotate(&xf, 0, -atan2f(flat, dy) - MOB_HALF_PI);
	v0 = -m->age * 0.01f;
	v1 = len / 32.0f - m->age * 0.01f;
	GX_LoadTexObj(&mob_tex[MOBTEX_CRYSTAL_BEAM], GX_TEXMAP0);
	GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT6, 18);
	for (i = 0; i <= 8; ++i) {
		f32 s = sinf((f32)(i % 8) * MOB_TWO_PI / 8.0f) * 0.75f, c = cosf((f32)(i % 8) * MOB_TWO_PI / 8.0f) * 0.75f, u = (f32)(i % 8) / 8.0f;
		for (k = 0; k < 2; ++k) {
			f32 in[3], out[3];
			int j;
			in[0] = k ? s : s * 0.2f;
			in[1] = k ? c : c * 0.2f;
			in[2] = k ? len : 0.0f;
			for (j = 0; j < 3; ++j) out[j] = xf.r[j][0] * in[0] + xf.r[j][1] * in[1] + xf.r[j][2] * in[2] + xf.t[j];
			world_vertex(out[0], out[1], out[2]);
			if (k) GX_Color4u8(255, 255, 255, 255);
			else GX_Color4u8(0, 0, 0, 255);
			GX_TexCoord2f32(u, k ? v0 : v1);
		}
	}
	GX_End();
}

static void boss_colours(const Mob *m, f32 height, int hurt, GXColor colours[6])
{
	GXColor light = portrait ? (GXColor){ 255, 255, 255, 255 } : light_color_at(floor_to_int(m->x), floor_to_int(m->y + height), floor_to_int(m->z));
	int f;
	for (f = 0; f < 6; ++f) {
		colours[f] = shade_colour(light, face_shades[face_shade[f]], 0xFFFFFF);
		if (hurt) {
			int r = colours[f].r * 7 / 10 + 76;
			colours[f].r = (u8)(r > 255 ? 255 : r);
			colours[f].g = (u8)(colours[f].g * 7 / 10);
			colours[f].b = (u8)(colours[f].b * 7 / 10);
		}
	}
}

/* The dragon's sheets: skin, eyes and the pattern it dissolves by. All are read at once, when a dragon first comes into view, and not in the middle of its death. */
static GXTexObj *dragon_texture(int which)
{
	static LateTexture late[3] = { { .name = "mob_ender_dragon.tpl" }, { .name = "mob_dragon_eyes.tpl" }, { .name = "mob_dragon_exploding.tpl" } };
	int i;
	for (i = 0; i < 3; ++i) {
		if (!sd_late_texture(&late[i], GX_NEAR)) return NULL;
	}
	return &late[which].tex;
}

/* Behind the loading screen, so that the End does not stall on them: they are the largest sheets there are. */
void mobs_dragon_load(void)
{
	dragon_texture(0);
}

static void draw_dragon(const Mob *m)
{
	const MobBoss *b = mobs_boss_state(m);
	GXColor colours[6], white[6];
	int f;
	if (!dragon_texture(0)) return;
	boss_colours(m, 1.0f, b->hurt_time > 0.0f || m->hurt_time > 0.0f, colours);
	for (f = 0; f < 6; ++f) white[f] = (GXColor){ 255, 255, 255, 255 };
	if (m->dying) {
		/* RenderDragon.renderModel: it dissolves as dragon_exploding's alpha is passed by, the skin drawn only where that left a mark */
		int gone = (int)(b->death * 255.0f / 200.0f);
		GX_LoadTexObj(dragon_texture(2), GX_TEXMAP0);
		GX_SetAlphaCompare(GX_GREATER, (u8)(gone > 255 ? 255 : gone), GX_AOP_AND, GX_ALWAYS, 0);
		dragon_model(m, colours, 0);
		GX_SetAlphaCompare(GX_GREATER, 127, GX_AOP_AND, GX_ALWAYS, 0);
		GX_SetZMode(GX_TRUE, GX_EQUAL, GX_FALSE);
	}
	GX_LoadTexObj(dragon_texture(0), GX_TEXMAP0);
	dragon_model(m, colours, 0);
	/* the eyes, added on top at full brightness */
	GX_LoadTexObj(dragon_texture(1), GX_TEXMAP0);
	GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
	GX_SetZMode(GX_TRUE, GX_EQUAL, GX_FALSE);
	dragon_model(m, white, 1);
	setup_mob_pipeline();
	if (b->crystal >= 0 && !m->dying && mobs[b->crystal].active && mobs[b->crystal].kind == MOB_ENDER_CRYSTAL) crystal_beam(m, &mobs[b->crystal]);
}

/* ModelEnderCrystal at twice size: the base, and two shells of glass about the core, each turned corner up and spinning, the whole bobbing. */
static void draw_crystal(const Mob *m)
{
	f32 t = m->age, spin = t * 3.0f * BOSS_RAD, bob = sinf(t * 0.2f) / 2.0f + 0.5f;
	GXColor colours[6];
	ModelXf xf;
	int i;
	bob = (bob * bob + bob) * 0.2f;
	boss_colours(m, 1.0f, 0, colours);
	xf_identity(&xf);
	xf_translate(&xf, m->x, m->y + 1.0f, m->z);
	xf_scale(&xf, 2.0f, 2.0f, 2.0f);
	xf_translate(&xf, 0.0f, -0.5f, 0.0f);
	GX_LoadTexObj(&mob_tex[MOBTEX_CRYSTAL], GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT6, 4 * 24);
	boss_box(&xf, &crystal_boxes[0], 64.0f, 32.0f, colours);
	xf_rotate(&xf, 1, spin);
	xf_translate(&xf, 0.0f, 0.8f + bob, 0.0f);
	for (i = 0; i < 3; ++i) {
		if (i) xf_scale(&xf, 0.875f, 0.875f, 0.875f);
		/* sixty degrees about the diagonal (1, 0, 1) */
		xf_rotate(&xf, 1, -MOB_PI / 4.0f);
		xf_rotate(&xf, 0, MOB_PI / 3.0f);
		xf_rotate(&xf, 1, MOB_PI / 4.0f);
		if (i) xf_rotate(&xf, 1, spin);
		boss_box(&xf, &crystal_boxes[i < 2 ? 1 : 2], 64.0f, 32.0f, colours);
	}
	GX_End();
}

/* RenderWitherSkull: a head facing the way it flies, at full brightness; a blue one takes the invulnerable skin. */
void mobs_draw_wither_skull(f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz, int blue)
{
	GXColor white[6];
	ModelXf xf;
	int f;
	for (f = 0; f < 6; ++f) white[f] = (GXColor){ 255, 255, 255, 255 };
	xf_identity(&xf);
	xf_translate(&xf, x, y, z);
	xf_scale(&xf, -1.0f, -1.0f, 1.0f);
	xf_rotate(&xf, 1, atan2f(vz, vx) + MOB_HALF_PI);
	xf_rotate(&xf, 0, atan2f(sqrtf(vx * vx + vz * vz), vy) - MOB_HALF_PI);
	GX_LoadTexObj(&mob_tex[blue ? MOBTEX_WITHER_BORN : MOBTEX_WITHER], GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT6, 24);
	boss_box(&xf, &skull_box, 64.0f, 64.0f, white);
	GX_End();
}
