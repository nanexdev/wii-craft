#include <math.h>
#include <string.h>
#include "names.h"
#include "enchant.h"
#include "render.h"
#include "relics.h"
#include "carts.h"
#include "weather.h"
#include "boats.h"
#include "signs.h"
#include "mob_models.h"
#include "arrows.h"
#include "flat_item.h"
#include "items.h"
#include "mobs.h"
#include "lighting.h"
#include "mesh.h"
#include "sd_assets.h"
#include "state.h"
#include "world.h"

#define MOB_UNIT 0.0625f /* one model pixel in blocks */
#define MOB_PI 3.1415927f
#define MOB_HALF_PI 1.5707963f
#define MOB_LEG_SWING 1.4f /* radians at full walk, quadrupeds and humanoid legs */
#define MOB_ARM_SWING 1.0f /* radians at full walk, humanoid arms */
#define MOB_TEXTURE_COUNT 72

enum { MOBTEX_PIG, MOBTEX_COW, MOBTEX_SHEEP, MOBTEX_SHEEP_FUR, MOBTEX_CHICKEN, MOBTEX_ZOMBIE, MOBTEX_SKELETON, MOBTEX_CREEPER, MOBTEX_SPIDER, MOBTEX_WOLF, MOBTEX_OCELOT, MOBTEX_ENDERMAN, MOBTEX_ENDERMAN_EYES, MOBTEX_CAVE_SPIDER, MOBTEX_SILVERFISH, MOBTEX_SPIDER_EYES, MOBTEX_SQUID, MOBTEX_BAT, MOBTEX_PIGZOMBIE, MOBTEX_MOOSHROOM, MOBTEX_SLIME, MOBTEX_MAGMA, MOBTEX_GHAST, MOBTEX_GHAST_SHOOTING, MOBTEX_BLAZE, MOBTEX_SNOWMAN, MOBTEX_PUMPKIN, MOBTEX_VILLAGER, MOBTEX_FARMER, MOBTEX_LIBRARIAN, MOBTEX_PRIEST, MOBTEX_SMITH, MOBTEX_BUTCHER, MOBTEX_IRON_GOLEM, MOBTEX_HORSE_WHITE, MOBTEX_HORSE_CREAMY, MOBTEX_HORSE_CHESTNUT, MOBTEX_HORSE_BROWN, MOBTEX_HORSE_BLACK, MOBTEX_HORSE_GRAY, MOBTEX_HORSE_DARKBROWN, MOBTEX_HORSE_MARK_WHITE, MOBTEX_HORSE_MARK_WHITEFIELD, MOBTEX_HORSE_MARK_WHITEDOTS, MOBTEX_HORSE_MARK_BLACKDOTS, MOBTEX_WITCH, MOBTEX_WITHER, MOBTEX_DRAGON, MOBTEX_CRYSTAL, MOBTEX_WITHER_SKELETON, MOBTEX_PIG_SADDLE, MOBTEX_WOLF_TAME, MOBTEX_WOLF_ANGRY, MOBTEX_WOLF_COLLAR, MOBTEX_CAT_BLACK, MOBTEX_CAT_RED, MOBTEX_CAT_SIAMESE, MOBTEX_BARDING_IRON, MOBTEX_BARDING_GOLD, MOBTEX_BARDING_DIAMOND, MOBTEX_DONKEY, MOBTEX_MULE, MOBTEX_UNDEAD_ZOMBIE, MOBTEX_UNDEAD_SKELETON, MOBTEX_LEAD_KNOT, MOBTEX_CREEPER_ARMOR, MOBTEX_ZOMBIE_VILLAGER, MOBTEX_WITHER_BORN, MOBTEX_DRAGON_EYES, MOBTEX_DRAGON_EXPLODING, MOBTEX_CRYSTAL_BEAM, MOBTEX_JACK };

typedef enum { MA_NONE, MA_HEAD, MA_LEG, MA_ARM, MA_RAISE, MA_AIM, MA_WING, MA_SPIDER_LEG, MA_WOLF_TAIL, MA_OCELOT_LEG, MA_OCELOT_TAIL, MA_ENDERMAN_ARM, MA_ENDERMAN_LEG, MA_SILVERFISH_SEGMENT, MA_SILVERFISH_PLATE, MA_SQUID_TENTACLE, MA_BAT_HEAD, MA_BAT_BODY, MA_BAT_WING, MA_BAT_TIP, MA_MAGMA_SLICE, MA_BLAZE_ROD, MA_GHAST_TENTACLE, MA_SNOW_BODY, MA_SNOW_ARM, MA_HALF_LEG, MA_GOLEM_LEG, MA_GOLEM_ARM, MA_HORSE_HEAD, MA_HORSE_TAIL, MA_HORSE_HIND, MA_HORSE_HIND_LOW, MA_HORSE_FRONT, MA_HORSE_FRONT_LOW, MA_HORSE_BODY, MA_HORSE_SADDLE, MA_HORSE_STIRRUP, MA_HORSE_REIN, MA_HORSE_BAG, MA_WITCH_NOSE } MobAnim;

typedef struct {
	f32 pivot[3]; /* rotation point, model pixels from the model origin */
	f32 min[3]; /* box corner relative to the pivot */
	s8 size[3];
	s16 uv[2];
	u8 anim;
	u8 phase; /* animation phase or segmented-body index */
	u8 overlay; /* drawn with the overlay texture */
	f32 grow; /* inflation in model pixels */
	f32 rot[3]; /* fixed rotation about X, Y, Z in radians */
	u8 mirror; /* swaps the box x sides, same as vanilla ModelRenderer.mirror */
	u8 parent; /* 1 + index of the part this one hangs from, 0 for none; the pivot is then relative to the parent's pivot */
	f32 scale; /* size of the box about the pivot, 0 for 1; the snow golem's pumpkin is a 16 pixel block drawn at 0.625 */
} MobPart;

typedef struct {
	const MobPart *parts;
	u8 count;
	u8 texture;
	u8 overlay_texture;
	u16 tex_h;
	s8 ground; /* feet height in model pixels */
	u16 tex_w; /* texture sheet width in pixels, 0 for 64 */
} MobModel;

#define MOB_MODEL(parts, texture, overlay, tex_h, ground) { parts, (u8)(sizeof(parts) / sizeof((parts)[0])), texture, overlay, tex_h, ground, 0 }
#define MOB_MODEL_W(parts, texture, overlay, tex_w, tex_h, ground) { parts, (u8)(sizeof(parts) / sizeof((parts)[0])), texture, overlay, tex_h, ground, tex_w }

/* Pig geometry from bhu and bhw, 64x32 sheet. */
static const MobPart pig_parts[] = {
	{ {0, 12, -6}, {-4, -4, -8}, {8, 8, 8}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 12, -6}, {-2, 0, -9}, {4, 3, 1}, {16, 16}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 11, 2}, {-5, -10, -7}, {10, 16, 8}, {28, 8}, MA_NONE, 0, 0, 0.0f, {MOB_HALF_PI} },
	{ {-3, 18, 7}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 0, 0, 0.0f, {0} },
	{ {3, 18, 7}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 1, 0, 0.0f, {0} },
	{ {-3, 18, -5}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 1, 0, 0.0f, {0} },
	{ {3, 18, -5}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 0, 0, 0.0f, {0} },
	/* ModelPig(0.5): the same boxes swelled, for the saddle texture */
	{ {0, 12, -6}, {-4, -4, -8}, {8, 8, 8}, {0, 0}, MA_HEAD, 0, 1, 0.5f, {0} },
	{ {0, 12, -6}, {-2, 0, -9}, {4, 3, 1}, {16, 16}, MA_HEAD, 0, 1, 0.5f, {0} },
	{ {0, 11, 2}, {-5, -10, -7}, {10, 16, 8}, {28, 8}, MA_NONE, 0, 1, 0.5f, {MOB_HALF_PI} },
	{ {-3, 18, 7}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 0, 1, 0.5f, {0} },
	{ {3, 18, 7}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 1, 1, 0.5f, {0} },
	{ {-3, 18, -5}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 1, 1, 0.5f, {0} },
	{ {3, 18, -5}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 0, 1, 0.5f, {0} },
};

/* Cow geometry from bhi (legs at +-4, z 7 and -6 as ModelCow sets them) and bhw, 64x32 sheet. Horns use UV 22,0 and the udder is a body box at UV 52,0. */
static const MobPart cow_parts[] = {
	{ {0, 4, -8}, {-4, -4, -6}, {8, 8, 6}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 4, -8}, {-5, -5, -4}, {1, 3, 1}, {22, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 4, -8}, {4, -5, -4}, {1, 3, 1}, {22, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 5, 2}, {-6, -10, -7}, {12, 18, 10}, {18, 4}, MA_NONE, 0, 0, 0.0f, {MOB_HALF_PI} },
	{ {0, 5, 2}, {-2, 2, -8}, {4, 6, 1}, {52, 0}, MA_NONE, 0, 0, 0.0f, {MOB_HALF_PI} },
	{ {-4, 12, 7}, {-2, 0, -2}, {4, 12, 4}, {0, 16}, MA_LEG, 0, 0, 0.0f, {0} },
	{ {4, 12, 7}, {-2, 0, -2}, {4, 12, 4}, {0, 16}, MA_LEG, 1, 0, 0.0f, {0} },
	{ {-4, 12, -6}, {-2, 0, -2}, {4, 12, 4}, {0, 16}, MA_LEG, 1, 0, 0.0f, {0} },
	{ {4, 12, -6}, {-2, 0, -2}, {4, 12, 4}, {0, 16}, MA_LEG, 0, 0, 0.0f, {0} },
};

/* Sheep head and legs from bhy with the wool overlay from bhx: body at 1.75 growth, head at 0.6, upper legs at 0.5. */
static const MobPart sheep_parts[] = {
	{ {0, 6, -8}, {-3, -4, -6}, {6, 6, 8}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {-3, 12, 7}, {-2, 0, -2}, {4, 12, 4}, {0, 16}, MA_LEG, 0, 0, 0.0f, {0} },
	{ {3, 12, 7}, {-2, 0, -2}, {4, 12, 4}, {0, 16}, MA_LEG, 1, 0, 0.0f, {0} },
	{ {-3, 12, -5}, {-2, 0, -2}, {4, 12, 4}, {0, 16}, MA_LEG, 1, 0, 0.0f, {0} },
	{ {3, 12, -5}, {-2, 0, -2}, {4, 12, 4}, {0, 16}, MA_LEG, 0, 0, 0.0f, {0} },
	{ {0, 5, 2}, {-4, -10, -7}, {8, 16, 6}, {28, 8}, MA_NONE, 0, 1, 1.75f, {MOB_HALF_PI} },
	{ {0, 6, -8}, {-3, -4, -4}, {6, 6, 6}, {0, 0}, MA_HEAD, 0, 1, 0.6f, {0} },
	{ {-3, 12, 7}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 0, 1, 0.5f, {0} },
	{ {3, 12, 7}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 1, 1, 0.5f, {0} },
	{ {-3, 12, -5}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 1, 1, 0.5f, {0} },
	{ {3, 12, -5}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 0, 1, 0.5f, {0} },
};

/* Chicken geometry from bhh, 64x32 sheet. Head pivot is y 15 in bhh. */
static const MobPart chicken_parts[] = {
	{ {0, 15, -4}, {-2, -6, -2}, {4, 6, 3}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 15, -4}, {-2, -4, -4}, {4, 2, 2}, {14, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 15, -4}, {-1, -2, -3}, {2, 2, 2}, {14, 4}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 16, 0}, {-3, -4, -3}, {6, 8, 6}, {0, 9}, MA_NONE, 0, 0, 0.0f, {MOB_HALF_PI} },
	{ {-2, 19, 1}, {-1, 0, -3}, {3, 5, 3}, {26, 0}, MA_LEG, 0, 0, 0.0f, {0} },
	{ {1, 19, 1}, {-1, 0, -3}, {3, 5, 3}, {26, 0}, MA_LEG, 1, 0, 0.0f, {0} },
	{ {-4, 13, 0}, {0, 0, -3}, {1, 4, 6}, {24, 13}, MA_WING, 0, 0, 0.0f, {0} },
	{ {4, 13, 0}, {-1, 0, -3}, {1, 4, 6}, {24, 13}, MA_WING, 1, 0, 0.0f, {0} },
};

/* Witch from bim: the villager body (UVs shared, sheet 64x128) with a wart on the nose and a four-tier hat leaning more with each tier. */
static const MobPart witch_parts[] = {
	{ {0, 0, 0}, {-4, -10, -4}, {8, 10, 8}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, -2, 0}, {-1, -1, -6}, {2, 4, 2}, {24, 0}, MA_WITCH_NOSE, 0, 0, 0.0f, {0}, 0, 1 },
	{ {0, 0, 0}, {-4, 0, -3}, {8, 12, 6}, {16, 20}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, 0, -3}, {8, 18, 6}, {0, 38}, MA_NONE, 0, 0, 0.5f, {0} },
	{ {0, 3, -1}, {-8, -2, -2}, {4, 8, 4}, {44, 22}, MA_NONE, 0, 0, 0.0f, {-0.75f, 0, 0} },
	{ {0, 3, -1}, {4, -2, -2}, {4, 8, 4}, {44, 22}, MA_NONE, 0, 0, 0.0f, {-0.75f, 0, 0} },
	{ {0, 3, -1}, {-4, 2, -2}, {8, 4, 4}, {40, 38}, MA_NONE, 0, 0, 0.0f, {-0.75f, 0, 0} },
	{ {-2, 12, 0}, {-2, 0, -2}, {4, 12, 4}, {0, 22}, MA_HALF_LEG, 0, 0, 0.0f, {0} },
	{ {2, 12, 0}, {-2, 0, -2}, {4, 12, 4}, {0, 22}, MA_HALF_LEG, 1, 0, 0.0f, {0}, 1 },
	{ {0, -2, 0}, {0, 3, -6.75f}, {1, 1, 1}, {0, 0}, MA_NONE, 0, 0, -0.25f, {0}, 0, 2 },
	{ {-5, -10.03125f, -5}, {0, 0, 0}, {10, 2, 10}, {0, 64}, MA_NONE, 0, 0, 0.0f, {0}, 0, 1 },
	{ {1.75f, -4, 2}, {0, 0, 0}, {7, 4, 7}, {0, 76}, MA_NONE, 0, 0, 0.0f, {-0.05235988f, 0, 0.02617994f}, 0, 11 },
	{ {1.75f, -4, 2}, {0, 0, 0}, {4, 4, 4}, {0, 87}, MA_NONE, 0, 0, 0.0f, {-0.10471976f, 0, 0.05235988f}, 0, 12 },
	{ {1.75f, -2, 2}, {0, 0, 0}, {1, 2, 1}, {0, 95}, MA_NONE, 0, 0, 0.25f, {-0.20943952f, 0, 0.10471976f}, 0, 13 },
};

/* Wither from bin, 64x64 sheet, at rest: ribs tipped 0.065 pi, tail 0.265 pi, three heads facing forward. */
static const MobPart wither_parts[] = {
	{ {0, 0, 0}, {-10, 3.9f, -0.5f}, {20, 3, 3}, {0, 16}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {-2, 6.9f, -0.5f}, {0, 0, 0}, {3, 10, 3}, {0, 22}, MA_NONE, 0, 0, 0.0f, {0.20420352f, 0, 0} },
	{ {0, 0, 0}, {-4, 1.5f, 0.5f}, {11, 2, 2}, {24, 22}, MA_NONE, 0, 0, 0.0f, {0}, 0, 2 },
	{ {0, 0, 0}, {-4, 4, 0.5f}, {11, 2, 2}, {24, 22}, MA_NONE, 0, 0, 0.0f, {0}, 0, 2 },
	{ {0, 0, 0}, {-4, 6.5f, 0.5f}, {11, 2, 2}, {24, 22}, MA_NONE, 0, 0, 0.0f, {0}, 0, 2 },
	{ {-2, 16.7f, 1.54f}, {0, 0, 0}, {3, 6, 3}, {12, 22}, MA_NONE, 0, 0, 0.0f, {0.83252203f, 0, 0} },
	{ {0, 0, 0}, {-4, -4, -4}, {8, 8, 8}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {-8, 4, 0}, {-4, -4, -4}, {6, 6, 6}, {32, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {10, 4, 0}, {-4, -4, -4}, {6, 6, 6}, {32, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
};

/* Zombie biped from bhm, 64x64 sheet. */
static const MobPart zombie_parts[] = {
	{ {0, 0, 0}, {-4, -8, -4}, {8, 8, 8}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, 0, -2}, {8, 12, 4}, {16, 16}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {-5, 2, 0}, {-3, -2, -2}, {4, 12, 4}, {40, 16}, MA_RAISE, 1, 0, 0.0f, {0} },
	{ {5, 2, 0}, {-1, -2, -2}, {4, 12, 4}, {40, 16}, MA_RAISE, 0, 0, 0.0f, {0}, 1 },
	{ {-1.9f, 12.0f, 0.0f}, {-2, 0, -2}, {4, 12, 4}, {0, 16}, MA_LEG, 0, 0, 0.0f, {0} },
	{ {1.9f, 12.0f, 0.0f}, {-2, 0, -2}, {4, 12, 4}, {0, 16}, MA_LEG, 1, 0, 0.0f, {0}, 1 },
};

/* Skeleton biped from bic, 2 pixel wide limbs, 64x32 sheet. */
static const MobPart skeleton_parts[] = {
	{ {0, 0, 0}, {-4, -8, -4}, {8, 8, 8}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, 0, -2}, {8, 12, 4}, {16, 16}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {-5, 2, 0}, {-1, -2, -1}, {2, 12, 2}, {40, 16}, MA_RAISE, 1, 0, 0.0f, {0} },
	{ {5, 2, 0}, {-1, -2, -1}, {2, 12, 2}, {40, 16}, MA_RAISE, 0, 0, 0.0f, {0}, 1 },
	{ {-2, 12, 0}, {-1, 0, -1}, {2, 12, 2}, {0, 16}, MA_LEG, 0, 0, 0.0f, {0} },
	{ {2, 12, 0}, {-1, 0, -1}, {2, 12, 2}, {0, 16}, MA_LEG, 1, 0, 0.0f, {0}, 1 },
};

/* Creeper from bhj, 64x32 sheet. Feet sit at 22 pixels. */
static const MobPart creeper_parts[] = {
	{ {0, 4, 0}, {-4, -8, -4}, {8, 8, 8}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 4, 0}, {-4, 0, -2}, {8, 12, 4}, {16, 16}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {-2, 16, 4}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 0, 0, 0.0f, {0} },
	{ {2, 16, 4}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 1, 0, 0.0f, {0} },
	{ {-2, 16, -4}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 1, 0, 0.0f, {0} },
	{ {2, 16, -4}, {-2, 0, -2}, {4, 6, 4}, {0, 16}, MA_LEG, 0, 0, 0.0f, {0} },
};

/* Spider from big, 64x32 sheet. Leg rotations are the fixed values from setRotationAngles and the spider leg anim. */
static const MobPart spider_parts[] = {
	{ {0, 15, -3}, {-4, -4, -8}, {8, 8, 8}, {32, 4}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 15, -3}, {-4, -4, -8}, {8, 8, 8}, {32, 4}, MA_HEAD, 0, 1, 0.0f, {0} },
	{ {0, 15, 0}, {-3, -3, -3}, {6, 6, 6}, {0, 0}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {0, 15, 9}, {-5, -4, -6}, {10, 8, 12}, {0, 12}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {-4, 15, 2}, {-15, -1, -1}, {16, 2, 2}, {18, 0}, MA_SPIDER_LEG, 0, 0, 0.0f, {0, 0.7853982f, -0.7853982f} },
	{ {4, 15, 2}, {-1, -1, -1}, {16, 2, 2}, {18, 0}, MA_SPIDER_LEG, 1, 0, 0.0f, {0, -0.7853982f, 0.7853982f} },
	{ {-4, 15, 1}, {-15, -1, -1}, {16, 2, 2}, {18, 0}, MA_SPIDER_LEG, 0, 0, 0.0f, {0, 0.3926991f, -0.5811947f} },
	{ {4, 15, 1}, {-1, -1, -1}, {16, 2, 2}, {18, 0}, MA_SPIDER_LEG, 1, 0, 0.0f, {0, -0.3926991f, 0.5811947f} },
	{ {-4, 15, 0}, {-15, -1, -1}, {16, 2, 2}, {18, 0}, MA_SPIDER_LEG, 0, 0, 0.0f, {0, -0.3926991f, -0.5811947f} },
	{ {4, 15, 0}, {-1, -1, -1}, {16, 2, 2}, {18, 0}, MA_SPIDER_LEG, 1, 0, 0.0f, {0, 0.3926991f, 0.5811947f} },
	{ {-4, 15, -1}, {-15, -1, -1}, {16, 2, 2}, {18, 0}, MA_SPIDER_LEG, 0, 0, 0.0f, {0, -0.7853982f, -0.7853982f} },
	{ {4, 15, -1}, {-1, -1, -1}, {16, 2, 2}, {18, 0}, MA_SPIDER_LEG, 1, 0, 0.0f, {0, 0.7853982f, 0.7853982f} },
};

/* ModelWolf geometry and UVs from the 1.7.10 client jar. */
static const MobPart wolf_parts[] = {
	{ {-1, 13.5f, -7}, {-3, -3, -2}, {6, 6, 4}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {-1, 13.5f, -7}, {-3, -5, 0}, {2, 2, 1}, {16, 14}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {-1, 13.5f, -7}, {1, -5, 0}, {2, 2, 1}, {16, 14}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {-1, 13.5f, -7}, {-1.5f, 0, -5}, {3, 3, 4}, {0, 10}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 14, 2}, {-4, -2, -3}, {6, 9, 6}, {18, 14}, MA_NONE, 0, 0, 0.0f, {MOB_HALF_PI} },
	{ {-1, 14, -3}, {-4, -3, -3}, {8, 6, 7}, {21, 0}, MA_NONE, 0, 0, 0.0f, {MOB_HALF_PI} },
	{ {-2.5f, 16, 7}, {-1, 0, -1}, {2, 8, 2}, {0, 18}, MA_LEG, 0, 0, 0.0f, {0} },
	{ {0.5f, 16, 7}, {-1, 0, -1}, {2, 8, 2}, {0, 18}, MA_LEG, 1, 0, 0.0f, {0} },
	{ {-2.5f, 16, -4}, {-1, 0, -1}, {2, 8, 2}, {0, 18}, MA_LEG, 1, 0, 0.0f, {0} },
	{ {0.5f, 16, -4}, {-1, 0, -1}, {2, 8, 2}, {0, 18}, MA_LEG, 0, 0, 0.0f, {0} },
	{ {-1, 12, 8}, {-1, 0, -1}, {2, 8, 2}, {9, 18}, MA_WOLF_TAIL, 0, 0, 0.0f, {0} },
};

/* ModelOcelot geometry and UVs from the 1.7.10 client jar. */
static const MobPart ocelot_parts[] = {
	{ {0, 15, -9}, {-2.5f, -2, -3}, {5, 4, 5}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 15, -9}, {-1.5f, 0, -4}, {3, 2, 2}, {0, 24}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 15, -9}, {-2, -3, 0}, {1, 1, 2}, {0, 10}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 15, -9}, {1, -3, 0}, {1, 1, 2}, {6, 10}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 12, -10}, {-2, 3, -8}, {4, 16, 6}, {20, 0}, MA_NONE, 0, 0, 0.0f, {MOB_HALF_PI} },
	{ {0, 15, 8}, {-0.5f, 0, 0}, {1, 8, 1}, {0, 15}, MA_OCELOT_TAIL, 0, 0, 0.0f, {0} },
	{ {0, 20, 14}, {-0.5f, 0, 0}, {1, 8, 1}, {4, 15}, MA_OCELOT_TAIL, 1, 0, 0.0f, {0} },
	{ {1.1f, 18, 5}, {-1, 0, 1}, {2, 6, 2}, {8, 13}, MA_OCELOT_LEG, 0, 0, 0.0f, {0} },
	{ {-1.1f, 18, 5}, {-1, 0, 1}, {2, 6, 2}, {8, 13}, MA_OCELOT_LEG, 1, 0, 0.0f, {0} },
	{ {1.2f, 13.8f, -5}, {-1, 0, 0}, {2, 10, 2}, {40, 0}, MA_OCELOT_LEG, 2, 0, 0.0f, {0} },
	{ {-1.2f, 13.8f, -5}, {-1, 0, 0}, {2, 10, 2}, {40, 0}, MA_OCELOT_LEG, 1, 0, 0.0f, {0} },
};

/* ModelEnderman replaces the biped headwear, body, arms, and legs. Pivots are the ones setRotationAngles leaves: head and headwear at y -13, arms at x +-5, legs at y -5. The glow pass redraws the head with the eyes texture. */
static const MobPart enderman_parts[] = {
	{ {0, -13, 0}, {-4, -8, -4}, {8, 8, 8}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, -13, 0}, {-4, -8, -4}, {8, 8, 8}, {0, 16}, MA_HEAD, 0, 0, -0.5f, {0} },
	{ {0, -14, 0}, {-4, 0, -2}, {8, 12, 4}, {32, 16}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {-5, -12, 0}, {-1, -2, -1}, {2, 30, 2}, {56, 0}, MA_ENDERMAN_ARM, 1, 0, 0.0f, {0} },
	{ {5, -12, 0}, {-1, -2, -1}, {2, 30, 2}, {56, 0}, MA_ENDERMAN_ARM, 0, 0, 0.0f, {0}, 1 },
	{ {-2, -5, 0}, {-1, 0, -1}, {2, 30, 2}, {56, 0}, MA_ENDERMAN_LEG, 0, 0, 0.0f, {0} },
	{ {2, -5, 0}, {-1, 0, -1}, {2, 30, 2}, {56, 0}, MA_ENDERMAN_LEG, 1, 0, 0.0f, {0}, 1 },
	{ {0, -13, 0}, {-4, -8, -4}, {8, 8, 8}, {0, 0}, MA_HEAD, 0, 1, 0.0f, {0} },
};

static const MobPart silverfish_parts[] = {
	{ {0, 22, -3.5f}, {-1.5f, 0, -1}, {3, 2, 2}, {0, 0}, MA_SILVERFISH_SEGMENT, 0, 0, 0.0f, {0} },
	{ {0, 21, -1.5f}, {-2, 0, -1}, {4, 3, 2}, {0, 4}, MA_SILVERFISH_SEGMENT, 1, 0, 0.0f, {0} },
	{ {0, 20, 1}, {-3, 0, -1.5f}, {6, 4, 3}, {0, 9}, MA_SILVERFISH_SEGMENT, 2, 0, 0.0f, {0} },
	{ {0, 21, 4}, {-1.5f, 0, -1.5f}, {3, 3, 3}, {0, 16}, MA_SILVERFISH_SEGMENT, 3, 0, 0.0f, {0} },
	{ {0, 22, 7}, {-1, 0, -1.5f}, {2, 2, 3}, {0, 22}, MA_SILVERFISH_SEGMENT, 4, 0, 0.0f, {0} },
	{ {0, 23, 9.5f}, {-1, 0, -1}, {2, 1, 2}, {11, 0}, MA_SILVERFISH_SEGMENT, 5, 0, 0.0f, {0} },
	{ {0, 23, 11.5f}, {-0.5f, 0, -1}, {1, 1, 2}, {13, 4}, MA_SILVERFISH_SEGMENT, 6, 0, 0.0f, {0} },
	{ {0, 16, 1}, {-5, 0, -1.5f}, {10, 8, 3}, {20, 0}, MA_SILVERFISH_PLATE, 0, 0, 0.0f, {0} },
	{ {0, 20, 7}, {-3, 0, -1.5f}, {6, 4, 3}, {20, 11}, MA_SILVERFISH_PLATE, 1, 0, 0.0f, {0} },
	{ {0, 19, -1.5f}, {-3, 0, -1}, {6, 5, 2}, {20, 18}, MA_SILVERFISH_PLATE, 2, 0, 0.0f, {0} },
};

/* ModelSquid from bih, 64x32 sheet: one body box and eight tentacles on a ring of radius 5, each turned to face outward. */
static const MobPart squid_parts[] = {
	{ {0, 8, 0}, {-6, -8, -6}, {12, 16, 12}, {0, 0}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {5.0f, 15, 0.0f}, {-1, 0, -1}, {2, 18, 2}, {48, 0}, MA_SQUID_TENTACLE, 0, 0, 0.0f, {0, 1.5707964f, 0} },
	{ {3.5355339f, 15, 3.5355339f}, {-1, 0, -1}, {2, 18, 2}, {48, 0}, MA_SQUID_TENTACLE, 1, 0, 0.0f, {0, 0.7853982f, 0} },
	{ {0.0f, 15, 5.0f}, {-1, 0, -1}, {2, 18, 2}, {48, 0}, MA_SQUID_TENTACLE, 2, 0, 0.0f, {0, 0.0f, 0} },
	{ {-3.5355339f, 15, 3.5355339f}, {-1, 0, -1}, {2, 18, 2}, {48, 0}, MA_SQUID_TENTACLE, 3, 0, 0.0f, {0, -0.7853982f, 0} },
	{ {-5.0f, 15, 0.0f}, {-1, 0, -1}, {2, 18, 2}, {48, 0}, MA_SQUID_TENTACLE, 4, 0, 0.0f, {0, -1.5707964f, 0} },
	{ {-3.5355339f, 15, -3.5355339f}, {-1, 0, -1}, {2, 18, 2}, {48, 0}, MA_SQUID_TENTACLE, 5, 0, 0.0f, {0, -2.3561945f, 0} },
	{ {0.0f, 15, -5.0f}, {-1, 0, -1}, {2, 18, 2}, {48, 0}, MA_SQUID_TENTACLE, 6, 0, 0.0f, {0, -3.1415927f, 0} },
	{ {3.5355339f, 15, -3.5355339f}, {-1, 0, -1}, {2, 18, 2}, {48, 0}, MA_SQUID_TENTACLE, 7, 0, 0.0f, {0, -3.9269908f, 0} },
};

/* ModelBat from bhc, 64x64 sheet. The ears hang from the head and the wings from the body; each wing tip hangs from its wing. */
static const MobPart bat_parts[] = {
	{ {0, 0, 0}, {-3, -3, -3}, {6, 6, 6}, {0, 0}, MA_BAT_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, -6, -2}, {3, 4, 1}, {24, 0}, MA_NONE, 0, 0, 0.0f, {0}, 0, 1 },
	{ {0, 0, 0}, {1, -6, -2}, {3, 4, 1}, {24, 0}, MA_NONE, 0, 0, 0.0f, {0}, 1, 1 },
	{ {0, 0, 0}, {-3, 4, -3}, {6, 12, 6}, {0, 16}, MA_BAT_BODY, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-5, 16, 0}, {10, 6, 1}, {0, 34}, MA_BAT_BODY, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-12, 1, 1.5f}, {10, 16, 1}, {42, 0}, MA_BAT_WING, 0, 0, 0.0f, {0}, 0, 4 },
	{ {-12, 1, 1.5f}, {-8, 1, 0}, {8, 12, 1}, {24, 16}, MA_BAT_TIP, 0, 0, 0.0f, {0}, 0, 6 },
	{ {0, 0, 0}, {2, 1, 1.5f}, {10, 16, 1}, {42, 0}, MA_BAT_WING, 1, 0, 0.0f, {0}, 1, 4 },
	{ {12, 1, 1.5f}, {0, 1, 0}, {8, 12, 1}, {24, 16}, MA_BAT_TIP, 1, 0, 0.0f, {0}, 1, 8 },
};


/* ModelSlime from bie, 64x32 sheet: the body with its eyes and mouth, and the translucent outer cube as the overlay. */
static const MobPart slime_parts[] = {
	{ {0, 0, 0}, {-3, 17, -3}, {6, 6, 6}, {0, 16}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-3.25f, 18, -3.5f}, {2, 2, 2}, {32, 0}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {1.25f, 18, -3.5f}, {2, 2, 2}, {32, 4}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {0, 21, -3.5f}, {1, 1, 1}, {32, 8}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, 16, -4}, {8, 8, 8}, {0, 0}, MA_NONE, 0, 1, 0.0f, {0} },
};

/* ModelMagmaCube from bho: eight one pixel slices that part as it squashes, and the core. Slices 2 and 3 use their own UVs. */
static const MobPart magma_parts[] = {
	{ {0, 0, 0}, {-4, 16, -4}, {8, 1, 8}, {0, 0}, MA_MAGMA_SLICE, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, 17, -4}, {8, 1, 8}, {0, 1}, MA_MAGMA_SLICE, 1, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, 18, -4}, {8, 1, 8}, {24, 10}, MA_MAGMA_SLICE, 2, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, 19, -4}, {8, 1, 8}, {24, 19}, MA_MAGMA_SLICE, 3, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, 20, -4}, {8, 1, 8}, {0, 4}, MA_MAGMA_SLICE, 4, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, 21, -4}, {8, 1, 8}, {0, 5}, MA_MAGMA_SLICE, 5, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, 22, -4}, {8, 1, 8}, {0, 6}, MA_MAGMA_SLICE, 6, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, 23, -4}, {8, 1, 8}, {0, 7}, MA_MAGMA_SLICE, 7, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-2, 18, -2}, {4, 4, 4}, {0, 16}, MA_NONE, 0, 0, 0.0f, {0} },
};

/* ModelGhast from bhl, 64x32 sheet: a 16 pixel body and nine tentacles whose lengths come from Random(1660), as the model constructor draws them. */
static const MobPart ghast_parts[] = {
	{ {0, 8, 0}, {-8, -8, -8}, {16, 16, 16}, {0, 0}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {-3.75f, 15, -5}, {-1, 0, -1}, {2, 8, 2}, {0, 0}, MA_GHAST_TENTACLE, 0, 0, 0.0f, {0} },
	{ {1.25f, 15, -5}, {-1, 0, -1}, {2, 13, 2}, {0, 0}, MA_GHAST_TENTACLE, 1, 0, 0.0f, {0} },
	{ {6.25f, 15, -5}, {-1, 0, -1}, {2, 9, 2}, {0, 0}, MA_GHAST_TENTACLE, 2, 0, 0.0f, {0} },
	{ {-6.25f, 15, 0}, {-1, 0, -1}, {2, 11, 2}, {0, 0}, MA_GHAST_TENTACLE, 3, 0, 0.0f, {0} },
	{ {-1.25f, 15, 0}, {-1, 0, -1}, {2, 11, 2}, {0, 0}, MA_GHAST_TENTACLE, 4, 0, 0.0f, {0} },
	{ {3.75f, 15, 0}, {-1, 0, -1}, {2, 10, 2}, {0, 0}, MA_GHAST_TENTACLE, 5, 0, 0.0f, {0} },
	{ {-3.75f, 15, 5}, {-1, 0, -1}, {2, 12, 2}, {0, 0}, MA_GHAST_TENTACLE, 6, 0, 0.0f, {0} },
	{ {1.25f, 15, 5}, {-1, 0, -1}, {2, 9, 2}, {0, 0}, MA_GHAST_TENTACLE, 7, 0, 0.0f, {0} },
	{ {6.25f, 15, 5}, {-1, 0, -1}, {2, 12, 2}, {0, 0}, MA_GHAST_TENTACLE, 8, 0, 0.0f, {0} },
};

/* ModelBlaze from bhd, 64x32 sheet: the head and twelve rods that circle it on three rings, placed each frame by part_pivot. */
static const MobPart blaze_parts[] = {
	{ {0, 0, 0}, {-4, -4, -4}, {8, 8, 8}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {0, 0, 0}, {2, 8, 2}, {0, 16}, MA_BLAZE_ROD, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {0, 0, 0}, {2, 8, 2}, {0, 16}, MA_BLAZE_ROD, 1, 0, 0.0f, {0} },
	{ {0, 0, 0}, {0, 0, 0}, {2, 8, 2}, {0, 16}, MA_BLAZE_ROD, 2, 0, 0.0f, {0} },
	{ {0, 0, 0}, {0, 0, 0}, {2, 8, 2}, {0, 16}, MA_BLAZE_ROD, 3, 0, 0.0f, {0} },
	{ {0, 0, 0}, {0, 0, 0}, {2, 8, 2}, {0, 16}, MA_BLAZE_ROD, 4, 0, 0.0f, {0} },
	{ {0, 0, 0}, {0, 0, 0}, {2, 8, 2}, {0, 16}, MA_BLAZE_ROD, 5, 0, 0.0f, {0} },
	{ {0, 0, 0}, {0, 0, 0}, {2, 8, 2}, {0, 16}, MA_BLAZE_ROD, 6, 0, 0.0f, {0} },
	{ {0, 0, 0}, {0, 0, 0}, {2, 8, 2}, {0, 16}, MA_BLAZE_ROD, 7, 0, 0.0f, {0} },
	{ {0, 0, 0}, {0, 0, 0}, {2, 8, 2}, {0, 16}, MA_BLAZE_ROD, 8, 0, 0.0f, {0} },
	{ {0, 0, 0}, {0, 0, 0}, {2, 8, 2}, {0, 16}, MA_BLAZE_ROD, 9, 0, 0.0f, {0} },
	{ {0, 0, 0}, {0, 0, 0}, {2, 8, 2}, {0, 16}, MA_BLAZE_ROD, 10, 0, 0.0f, {0} },
	{ {0, 0, 0}, {0, 0, 0}, {2, 8, 2}, {0, 16}, MA_BLAZE_ROD, 11, 0, 0.0f, {0} },
};

/* ModelHorse from bhs, 128x128 sheet, the plain horse without saddle, bridle or armour. The head carries the jaw, ears, neck and mane, which vanilla copies from it every frame. Every leg is a thigh with a shin below it and a hoof on the shin; the shins follow their thigh because vanilla places them 7 pixels along its swing. */
static const MobPart horse_parts[] = {
	{ {0, 4, -10}, {-2.5f, -10, -1.5f}, {5, 5, 7}, {0, 0}, MA_HORSE_HEAD, 0, 0, 0.0f, {0.5235988f, 0, 0} },
	{ {0, 0.02f, 0.02f}, {-2, -10, -7}, {4, 3, 6}, {24, 18}, MA_NONE, 0, 0, 0.0f, {0}, 0, 1 },
	{ {0, 0, 0}, {-2, -7, -6.5f}, {4, 2, 5}, {24, 27}, MA_NONE, 0, 0, 0.0f, {0}, 0, 1 },
	{ {0, 0, 0}, {0.45f, -12, 4}, {2, 3, 1}, {0, 0}, MA_NONE, 0, 4, 0.0f, {0}, 0, 1 },
	{ {0, 0, 0}, {-2.45f, -12, 4}, {2, 3, 1}, {0, 0}, MA_NONE, 0, 4, 0.0f, {0}, 0, 1 },
	{ {0, 0, 0}, {-2.05f, -9.8f, -2}, {4, 14, 8}, {0, 12}, MA_NONE, 0, 0, 0.0f, {0}, 0, 1 },
	{ {0, 0, 0}, {-1, -11.5f, 5}, {2, 16, 4}, {58, 0}, MA_NONE, 0, 0, 0.0f, {0}, 0, 1 },
	{ {0, 11, 9}, {-5, -8, -19}, {10, 10, 24}, {0, 34}, MA_HORSE_BODY, 0, 0, 0.0f, {0} },
	{ {0, 3, 14}, {-1, -1, 0}, {2, 2, 3}, {44, 0}, MA_HORSE_TAIL, 0, 0, 0.0f, {0} },
	{ {0, 3, 14}, {-1.5f, -2, 3}, {3, 4, 7}, {38, 7}, MA_HORSE_TAIL, 0, 0, 0.0f, {0} },
	{ {0, 3, 14}, {-1.5f, -4.5f, 9}, {3, 4, 7}, {24, 3}, MA_HORSE_TAIL, 0, 0, 0.0f, {-0.2618f, 0, 0} },
	{ {4, 9, 11}, {-2.5f, -2, -2.5f}, {4, 9, 5}, {78, 29}, MA_HORSE_HIND, 0, 0, 0.0f, {0} },
	{ {0, 7, 0}, {-2, 0, -1.5f}, {3, 5, 3}, {78, 43}, MA_HORSE_HIND_LOW, 0, 0, 0.0f, {0}, 0, 12 },
	{ {0, 0, 0}, {-2.5f, 5.1f, -2}, {4, 3, 4}, {78, 51}, MA_NONE, 0, 0, 0.0f, {0}, 0, 13 },
	{ {-4, 9, 11}, {-1.5f, -2, -2.5f}, {4, 9, 5}, {96, 29}, MA_HORSE_HIND, 1, 0, 0.0f, {0} },
	{ {0, 7, 0}, {-1, 0, -1.5f}, {3, 5, 3}, {96, 43}, MA_HORSE_HIND_LOW, 1, 0, 0.0f, {0}, 0, 15 },
	{ {0, 0, 0}, {-1.5f, 5.1f, -2}, {4, 3, 4}, {96, 51}, MA_NONE, 0, 0, 0.0f, {0}, 0, 16 },
	{ {4, 9, -8}, {-1.9f, -1, -2.1f}, {3, 8, 4}, {44, 29}, MA_HORSE_FRONT, 0, 0, 0.0f, {0} },
	{ {0, 7, 0}, {-1.9f, 0, -1.6f}, {3, 5, 3}, {44, 41}, MA_HORSE_FRONT_LOW, 0, 0, 0.0f, {0}, 0, 18 },
	{ {0, 0, 0}, {-2.4f, 5.1f, -2.1f}, {4, 3, 4}, {44, 51}, MA_NONE, 0, 0, 0.0f, {0}, 0, 19 },
	{ {-4, 9, -8}, {-1.1f, -1, -2.1f}, {3, 8, 4}, {60, 29}, MA_HORSE_FRONT, 1, 0, 0.0f, {0} },
	{ {0, 7, 0}, {-1.1f, 0, -1.6f}, {3, 5, 3}, {60, 41}, MA_HORSE_FRONT_LOW, 1, 0, 0.0f, {0}, 0, 21 },
	{ {0, 0, 0}, {-1.6f, 5.1f, -2.1f}, {4, 3, 4}, {60, 51}, MA_NONE, 0, 0, 0.0f, {0}, 0, 22 },
	/* The tack of a saddled horse (overlay 2), from the coat sheet: seat, pommel and cantle, stirrups, bridle and bit; overlay 3 are the reins, shown with a rider. */
	{ {0, 2, 2}, {-5, 0, -3}, {10, 1, 8}, {80, 0}, MA_HORSE_SADDLE, 0, 2, 0.0f, {0} },
	{ {0, 2, 2}, {-1.5f, -1, -3}, {3, 1, 2}, {106, 9}, MA_HORSE_SADDLE, 0, 2, 0.0f, {0} },
	{ {0, 2, 2}, {-4, -1, 3}, {8, 1, 2}, {80, 9}, MA_HORSE_SADDLE, 0, 2, 0.0f, {0} },
	{ {5, 3, 2}, {-0.5f, 0, -0.5f}, {1, 6, 1}, {70, 0}, MA_HORSE_STIRRUP, 0, 2, 0.0f, {0} },
	{ {5, 3, 2}, {-0.5f, 6, -1}, {1, 2, 2}, {74, 0}, MA_HORSE_STIRRUP, 0, 2, 0.0f, {0} },
	{ {-5, 3, 2}, {-0.5f, 0, -0.5f}, {1, 6, 1}, {80, 0}, MA_HORSE_STIRRUP, 1, 2, 0.0f, {0} },
	{ {-5, 3, 2}, {-0.5f, 6, -1}, {1, 2, 2}, {74, 4}, MA_HORSE_STIRRUP, 1, 2, 0.0f, {0} },
	{ {0, 0, 0}, {-2.5f, -10.1f, -7}, {5, 5, 12}, {80, 12}, MA_NONE, 0, 2, 0.2f, {0}, 0, 1 },
	{ {0, 0, 0}, {1.5f, -8, -4}, {1, 2, 2}, {74, 13}, MA_NONE, 0, 2, 0.0f, {0}, 0, 1 },
	{ {0, 0, 0}, {-2.5f, -8, -4}, {1, 2, 2}, {74, 13}, MA_NONE, 0, 2, 0.0f, {0}, 0, 1 },
	{ {0, 4, -10}, {2.6f, -6, -6}, {0, 3, 16}, {44, 10}, MA_HORSE_REIN, 0, 3, 0.0f, {0} },
	{ {0, 4, -10}, {-2.6f, -6, -6}, {0, 3, 16}, {44, 5}, MA_HORSE_REIN, 0, 3, 0.0f, {0} },
	/* the long ears of donkeys and mules (overlay 5, the short ones above are 4) and the two chests (6) */
	{ {0, 0, 0}, {-2, -16, 4}, {2, 7, 1}, {0, 12}, MA_NONE, 0, 5, 0.0f, {0, 0, 0.2617994f}, 0, 1 },
	{ {0, 0, 0}, {0, -16, 4}, {2, 7, 1}, {0, 12}, MA_NONE, 0, 5, 0.0f, {0, 0, -0.2617994f}, 0, 1 },
	{ {-7.5f, 3, 10}, {-3, 0, 0}, {8, 8, 3}, {0, 34}, MA_HORSE_BAG, 0, 6, 0.0f, {0, MOB_HALF_PI, 0} },
	{ {4.5f, 3, 10}, {-3, 0, 0}, {8, 8, 3}, {0, 47}, MA_HORSE_BAG, 1, 6, 0.0f, {0, MOB_HALF_PI, 0} },
};

/* ModelSnowMan from bif, 64x64 sheet, every box shrunk by half a pixel. The arms are placed by part_pivot; the pumpkin is the head's equipped block. */
static const MobPart snowman_parts[] = {
	{ {0, 13, 0}, {-5, -10, -5}, {10, 10, 10}, {0, 16}, MA_SNOW_BODY, 0, 0, -0.5f, {0} },
	{ {0, 4, 0}, {-4, -8, -4}, {8, 8, 8}, {0, 0}, MA_HEAD, 0, 0, -0.5f, {0} },
	{ {5, 6, 0}, {-1, 0, -1}, {12, 2, 2}, {32, 0}, MA_SNOW_ARM, 0, 0, -0.5f, {0, 0, 1.0f} },
	{ {-5, 6, 0}, {-1, 0, -1}, {12, 2, 2}, {32, 0}, MA_SNOW_ARM, 1, 0, -0.5f, {0, 0, -1.0f} },
	{ {0, 24, 0}, {-6, -12, -6}, {12, 12, 12}, {0, 36}, MA_NONE, 0, 0, -0.5f, {0} },
	{ {0, 4, 0}, {-8, -16.8f, -8}, {16, 16, 16}, {0, 0}, MA_HEAD, 0, 1, 0.0f, {0}, 0, 0, 0.625f },
};

/* ModelVillager from bik, 64x64 sheet: the head carries the nose, the body its jacket, and the arms are one folded block. */
static const MobPart villager_parts[] = {
	{ {0, 0, 0}, {-4, -10, -4}, {8, 10, 8}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, -2, 0}, {-1, -1, -6}, {2, 4, 2}, {24, 0}, MA_NONE, 0, 0, 0.0f, {0}, 0, 1 },
	{ {0, 0, 0}, {-4, 0, -3}, {8, 12, 6}, {16, 20}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, 0, -3}, {8, 18, 6}, {0, 38}, MA_NONE, 0, 0, 0.5f, {0} },
	{ {0, 3, -1}, {-8, -2, -2}, {4, 8, 4}, {44, 22}, MA_NONE, 0, 0, 0.0f, {-0.75f, 0, 0} },
	{ {0, 3, -1}, {4, -2, -2}, {4, 8, 4}, {44, 22}, MA_NONE, 0, 0, 0.0f, {-0.75f, 0, 0} },
	{ {0, 3, -1}, {-4, 2, -2}, {8, 4, 4}, {40, 38}, MA_NONE, 0, 0, 0.0f, {-0.75f, 0, 0} },
	{ {-2, 12, 0}, {-2, 0, -2}, {4, 12, 4}, {0, 22}, MA_HALF_LEG, 0, 0, 0.0f, {0} },
	{ {2, 12, 0}, {-2, 0, -2}, {4, 12, 4}, {0, 22}, MA_HALF_LEG, 1, 0, 0.0f, {0}, 1 },
};

/* ModelIronGolem from bij, 128x128 sheet: head with nose, body with its waist, two 30 pixel arms and two legs. */
static const MobPart iron_golem_parts[] = {
	{ {0, -7, -2}, {-4, -12, -5.5f}, {8, 10, 8}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, -7, -2}, {-1, -5, -7.5f}, {2, 4, 2}, {24, 0}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, -7, 0}, {-9, -2, -6}, {18, 12, 11}, {0, 40}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {0, -7, 0}, {-4.5f, 10, -3}, {9, 5, 6}, {0, 70}, MA_NONE, 0, 0, 0.5f, {0} },
	{ {0, -7, 0}, {-13, -2.5f, -3}, {4, 30, 6}, {60, 21}, MA_GOLEM_ARM, 0, 0, 0.0f, {0} },
	{ {0, -7, 0}, {9, -2.5f, -3}, {4, 30, 6}, {60, 58}, MA_GOLEM_ARM, 1, 0, 0.0f, {0} },
	{ {-4, 11, 0}, {-3.5f, -3, -3}, {6, 16, 5}, {37, 0}, MA_GOLEM_LEG, 0, 0, 0.0f, {0} },
	{ {5, 11, 0}, {-3.5f, -3, -3}, {6, 16, 5}, {60, 0}, MA_GOLEM_LEG, 1, 0, 0.0f, {0}, 1 },
};

static const MobModel mob_models[MOB_COUNT] = {
	MOB_MODEL(pig_parts, MOBTEX_PIG, MOBTEX_PIG_SADDLE, 32, 24),
	MOB_MODEL(cow_parts, MOBTEX_COW, MOBTEX_COW, 32, 24),
	MOB_MODEL(sheep_parts, MOBTEX_SHEEP, MOBTEX_SHEEP_FUR, 32, 24),
	MOB_MODEL(chicken_parts, MOBTEX_CHICKEN, MOBTEX_CHICKEN, 32, 24),
	MOB_MODEL(zombie_parts, MOBTEX_ZOMBIE, MOBTEX_ZOMBIE, 64, 24),
	MOB_MODEL(skeleton_parts, MOBTEX_SKELETON, MOBTEX_SKELETON, 32, 24),
	MOB_MODEL(creeper_parts, MOBTEX_CREEPER, MOBTEX_CREEPER, 32, 22),
	MOB_MODEL(spider_parts, MOBTEX_SPIDER, MOBTEX_SPIDER_EYES, 32, 24),
	MOB_MODEL(wolf_parts, MOBTEX_WOLF, MOBTEX_WOLF_COLLAR, 32, 24),
	MOB_MODEL(ocelot_parts, MOBTEX_OCELOT, MOBTEX_OCELOT, 32, 24),
	MOB_MODEL(enderman_parts, MOBTEX_ENDERMAN, MOBTEX_ENDERMAN_EYES, 32, 25),
	MOB_MODEL(spider_parts, MOBTEX_CAVE_SPIDER, MOBTEX_SPIDER_EYES, 32, 24),
	MOB_MODEL(silverfish_parts, MOBTEX_SILVERFISH, MOBTEX_SILVERFISH, 32, 24),
	MOB_MODEL(zombie_parts, MOBTEX_PIGZOMBIE, MOBTEX_PIGZOMBIE, 64, 24),
	MOB_MODEL(squid_parts, MOBTEX_SQUID, MOBTEX_SQUID, 32, 24),
	MOB_MODEL(cow_parts, MOBTEX_MOOSHROOM, MOBTEX_MOOSHROOM, 32, 24),
	MOB_MODEL(bat_parts, MOBTEX_BAT, MOBTEX_BAT, 64, 24),
	MOB_MODEL(slime_parts, MOBTEX_SLIME, MOBTEX_SLIME, 32, 24),
	MOB_MODEL(magma_parts, MOBTEX_MAGMA, MOBTEX_MAGMA, 32, 24),
	MOB_MODEL(ghast_parts, MOBTEX_GHAST, MOBTEX_GHAST, 32, 24),
	MOB_MODEL(blaze_parts, MOBTEX_BLAZE, MOBTEX_BLAZE, 32, 24),
	MOB_MODEL(snowman_parts, MOBTEX_SNOWMAN, MOBTEX_PUMPKIN, 64, 24),
	MOB_MODEL(villager_parts, MOBTEX_VILLAGER, MOBTEX_VILLAGER, 64, 24),
	MOB_MODEL_W(iron_golem_parts, MOBTEX_IRON_GOLEM, MOBTEX_IRON_GOLEM, 128, 128, 24),
	MOB_MODEL_W(horse_parts, MOBTEX_HORSE_WHITE, MOBTEX_HORSE_MARK_WHITE, 128, 128, 24),
	MOB_MODEL_W(witch_parts, MOBTEX_WITCH, MOBTEX_WITCH, 64, 128, 24),
	MOB_MODEL(zombie_parts, MOBTEX_ZOMBIE, MOBTEX_ZOMBIE, 64, 24),
	MOB_MODEL(wither_parts, MOBTEX_WITHER, MOBTEX_WITHER, 64, 24),
	{ NULL, 0, MOBTEX_DRAGON, MOBTEX_DRAGON, 256, 24, 256 },
	{ NULL, 0, MOBTEX_CRYSTAL, MOBTEX_CRYSTAL, 32, 24, 0 },
};

/* Models whose overlay pass glows at full brightness: enderman and spider eyes. */
static const u8 mob_glow[MOB_COUNT] = { [MOB_SPIDER] = 1, [MOB_CAVE_SPIDER] = 1, [MOB_ENDERMAN] = 1 };

/* Mobs lit at full brightness whatever the light: getBrightnessForRender of the magma cube and blaze. */
static const u8 mob_fullbright[MOB_COUNT] = { [MOB_MAGMA_CUBE] = 1, [MOB_BLAZE] = 1 };

/* Models whose overlay pass is translucent rather than alpha tested: the slime's outer cube. */
static const u8 mob_blend[MOB_COUNT] = { [MOB_SLIME] = 1, [MOB_HORSE] = 1 };

/* NULL: the dragon's three big sheets, read when the first dragon is seen (boss_models.inc). */
static const char *const mob_texture_files[MOB_TEXTURE_COUNT] = {
	"mob_pig.tpl", "mob_cow.tpl", "mob_sheep.tpl", "mob_sheep_fur.tpl", "mob_chicken.tpl", "mob_zombie.tpl", "mob_skeleton.tpl", "mob_creeper.tpl", "mob_spider.tpl", "mob_wolf.tpl", "mob_ocelot.tpl", "mob_enderman.tpl", "mob_enderman_eyes.tpl", "mob_cave_spider.tpl", "mob_silverfish.tpl", "mob_spider_eyes.tpl", "mob_squid.tpl", "mob_bat.tpl", "mob_zombie_pigman.tpl", "mob_mooshroom.tpl", "mob_slime.tpl", "mob_magmacube.tpl", "mob_ghast.tpl", "mob_ghast_shooting.tpl", "mob_blaze.tpl", "mob_snowman.tpl", "mob_pumpkin_head.tpl", "mob_villager.tpl", "mob_farmer.tpl", "mob_librarian.tpl", "mob_priest.tpl", "mob_smith.tpl", "mob_butcher.tpl", "mob_iron_golem.tpl", "mob_horse_white.tpl", "mob_horse_creamy.tpl", "mob_horse_chestnut.tpl", "mob_horse_brown.tpl", "mob_horse_black.tpl", "mob_horse_gray.tpl", "mob_horse_darkbrown.tpl", "mob_horse_markings_white.tpl", "mob_horse_markings_whitefield.tpl", "mob_horse_markings_whitedots.tpl", "mob_horse_markings_blackdots.tpl", "mob_witch.tpl", "mob_wither.tpl", NULL, "mob_ender_crystal.tpl", "mob_wither_skeleton.tpl", "mob_pig_saddle.tpl",
	"mob_wolf_tame.tpl", "mob_wolf_angry.tpl", "mob_wolf_collar.tpl", "mob_cat_black.tpl", "mob_cat_red.tpl", "mob_cat_siamese.tpl", "mob_barding_iron.tpl", "mob_barding_gold.tpl", "mob_barding_diamond.tpl", "mob_donkey.tpl", "mob_mule.tpl", "mob_undead_zombie.tpl", "mob_undead_skeleton.tpl", "mob_lead_knot.tpl", "mob_creeper_armor.tpl", "mob_zombie_villager.tpl", "mob_wither_invulnerable.tpl", NULL, NULL, "mob_crystal_beam.tpl", "mob_jack_head.tpl" };

/* Shade index per face: top, bottom, front, back, right, left. */
static const int face_shade[6] = { 0, 1, 2, 2, 3, 3 };

/* Vanilla ModelBox quad corners, corner index is x + 2y + 4z with the high bit at the max side. Faces: top (min y), bottom (max y), front (min z), back (max z), right (min x), left (max x). */
const u8 model_box_corners[6][4] = {
	{ 5, 4, 0, 1 }, { 3, 2, 6, 7 }, { 1, 0, 2, 3 }, { 4, 5, 7, 6 }, { 0, 4, 6, 2 }, { 5, 1, 3, 7 }
};

static int silverfish_section(const MobPart *part)
{
	static const u8 plate_section[3] = { 2, 4, 1 };
	return part->anim == MA_SILVERFISH_SEGMENT ? part->phase : plate_section[part->phase];
}

static TPLFile armor_tpl;
static GXTexObj armor_tex;
static TPLFile mob_tpl[MOB_TEXTURE_COUNT];
static GXTexObj mob_tex[MOB_TEXTURE_COUNT];

static int player_load_textures(void);

int mobs_load_textures(void)
{
	int i;
	for (i = 0; i < MOB_TEXTURE_COUNT; ++i) {
		if (!mob_texture_files[i]) continue;
		if (!sd_asset_open_tpl(&mob_tpl[i], mob_texture_files[i], NULL)) return 0;
		if (TPL_GetTexture(&mob_tpl[i], 0, &mob_tex[i]) < 0) return 0;
		GX_InitTexObjFilterMode(&mob_tex[i], GX_NEAR, GX_NEAR);
		GX_InitTexObjWrapMode(&mob_tex[i], GX_CLAMP, GX_CLAMP);
		if (i == MOBTEX_CREEPER_ARMOR || i == MOBTEX_WITHER_BORN || i == MOBTEX_CRYSTAL_BEAM) GX_InitTexObjWrapMode(&mob_tex[i], GX_REPEAT, GX_REPEAT); /* it scrolls */
	}
	return arrows_load_textures() && boats_load_textures() && carts_load_textures() && relics_load_textures() && player_load_textures() && signs_load_textures() && weather_load_textures();
}

/* Vertex format and TEV setup for lit, textured mob boxes. */
void setup_mob_pipeline(void)
{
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
	GX_SetAlphaCompare(GX_GREATER, 127, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_FALSE); /* alpha-tested, so depth is written only where the texel is opaque */
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	set_world_fog(0);
}

#define MOB_TWO_PI (2.0f * MOB_PI)

/* An angle brought into the half turns about zero. */
static f32 wrap_angle(f32 a)
{
	while (a > MOB_PI) a -= MOB_TWO_PI;
	while (a < -MOB_PI) a += MOB_TWO_PI;
	return a;
}

static f32 golem_wave(f32 x, f32 p);

/* Model pixel point to world space. The feet stay at the mob position and the model turns with the body. */
static f32 mob_scale_y; /* vertical scale of the mob being drawn, set by draw_mob */
static f32 mob_offset_y; /* extra height of the mob being drawn in blocks, set by draw_mob */
static f32 mob_roll; /* roll of the mob being drawn about its forward axis, radians: the death fall and the iron golem's walk */

static void mob_point(const Mob *m, const MobModel *model, f32 scale, f32 ms, f32 mc, const f32 p[3], f32 out[3])
{
	f32 lateral = p[0] * MOB_UNIT * scale;
	f32 forward = -p[2] * MOB_UNIT * scale;
	f32 up = (model->ground - p[1]) * MOB_UNIT * mob_scale_y;
	if (m->kind == MOB_SQUID) {
		/* RenderSquid.rotateCorpse: up half a block, yaw, pitch about the side axis, spin about the body axis, then 1.2 back down. */
		f32 pitch = -m->sq_pitch * (MOB_PI / 180.0f), spin = m->sq_spin * (MOB_PI / 180.0f);
		f32 y = up - 1.2f, x1 = lateral * cosf(spin) + forward * sinf(spin), z1 = -lateral * sinf(spin) + forward * cosf(spin);
		f32 y2 = y * cosf(pitch) - z1 * sinf(pitch), z2 = y * sinf(pitch) + z1 * cosf(pitch);
		out[0] = m->x + x1 * mc + z2 * ms;
		out[1] = m->y + 0.5f + y2;
		out[2] = m->z - x1 * ms + z2 * mc;
		return;
	}
	if (mob_roll != 0.0f) {
		f32 lat = lateral * cosf(mob_roll) - up * sinf(mob_roll);
		up = lateral * sinf(mob_roll) + up * cosf(mob_roll);
		lateral = lat;
	}
	out[0] = m->x + lateral * mc + forward * ms;
	out[1] = m->y + m->lift + mob_offset_y + up;
	out[2] = m->z - lateral * ms + forward * mc;
}

/* ModelIronGolem.a: a triangle wave of period p that runs from 1 to -1 and back. */
static f32 golem_wave(f32 x, f32 p)
{
	return (fabsf(fmodf(x, p) - p * 0.5f) - p * 0.25f) / (p * 0.25f);
}

/* Rotation of one part for the mob's pose. Limb swing uses the vanilla 0.6662 walk factor. */
/* ModelWolf.setLivingAnimations and ModelOcelot's sitting state: where each moved part goes, and its pitch. */
typedef struct {
	u8 part;
	f32 pivot[3], pitch;
} PetPose;

static const PetPose wolf_sit[] = {
	{ 4, {0, 18, 0}, 0.7853982f }, { 5, {-1, 16, -3}, 1.2566371f },
	{ 6, {-2.5f, 22, 2}, 4.712389f }, { 7, {0.5f, 22, 2}, 4.712389f },
	{ 8, {-2.49f, 17, -4}, 5.811947f }, { 9, {0.51f, 17, -4}, 5.811947f },
	{ 10, {-1, 21, 6}, -1.0f }, /* the tail keeps its own angle */
};
static const PetPose cat_sit[] = {
	{ 0, {0, 11.7f, -8}, -1.0f }, { 1, {0, 11.7f, -8}, -1.0f }, { 2, {0, 11.7f, -8}, -1.0f }, { 3, {0, 11.7f, -8}, -1.0f },
	{ 4, {0, 8, -5}, 0.7853982f }, { 5, {0, 23, 6}, 1.7278761f }, { 6, {0, 22, 13.2f}, 2.670354f },
	{ 7, {1.1f, 21, 1}, -1.5707964f }, { 8, {-1.1f, 21, 1}, -1.5707964f },
	{ 9, {1.2f, 15.8f, -7}, -0.15707964f }, { 10, {-1.2f, 15.8f, -7}, -0.15707964f },
};
/* the low stalk of a cat coming for a fish, and the flat run of one bolting */
static const PetPose cat_stalk[] = {
	{ 0, {0, 17, -9}, -1.0f }, { 1, {0, 17, -9}, -1.0f }, { 2, {0, 17, -9}, -1.0f }, { 3, {0, 17, -9}, -1.0f },
	{ 4, {0, 13, -10}, -1.0f }, { 5, {0, 16, 8}, 1.5707964f }, { 6, {0, 16, 16}, 1.5707964f },
};
static const PetPose cat_bolt[] = {
	{ 5, {0, 15, 8}, 1.5707964f }, { 6, {0, 15, 16}, 1.5707964f },
};

static const PetPose *pet_pose(const MobPart *p, const Mob *m)
{
	const PetPose *pose;
	int count, part, i;
	if (m->kind == MOB_WOLF && m->sitting) {
		pose = wolf_sit;
		count = (int)(sizeof wolf_sit / sizeof wolf_sit[0]);
		part = (int)(p - wolf_parts);
	} else if (m->kind == MOB_OCELOT && m->sitting) {
		pose = cat_sit;
		count = (int)(sizeof cat_sit / sizeof cat_sit[0]);
		part = (int)(p - ocelot_parts);
	} else if (m->kind == MOB_OCELOT && m->moving && m->follow == MOB_GOAL_FISH) {
		pose = cat_stalk;
		count = (int)(sizeof cat_stalk / sizeof cat_stalk[0]);
		part = (int)(p - ocelot_parts);
	} else if (m->kind == MOB_OCELOT && m->moving && m->follow == MOB_GOAL_BOLT) {
		pose = cat_bolt;
		count = (int)(sizeof cat_bolt / sizeof cat_bolt[0]);
		part = (int)(p - ocelot_parts);
	} else {
		return NULL;
	}
	for (i = 0; i < count; ++i)
		if (pose[i].part == part) return &pose[i];
	return NULL;
}

static void part_pose_plain(const MobPart *p, const Mob *m, f32 rot[3]);

/* EntityWolf.getShakeAngle: a roll that runs down the body, each part a little behind the head. */
static f32 wolf_shake(const Mob *m, const MobPart *p)
{
	f32 offset, f;
	if (p->anim == MA_HEAD) offset = 0.0f;
	else if (p->anim == MA_WOLF_TAIL) offset = -0.2f;
	else if (p->uv[0] == 21) offset = -0.08f; /* mane */
	else if (p->uv[0] == 18 && p->uv[1] == 14) offset = -0.16f; /* body */
	else return 0.0f;
	f = fminf(fmaxf((m->shake + offset) / 1.8f, 0.0f), 1.0f);
	return sinf(f * MOB_PI) * sinf(f * MOB_PI * 11.0f) * 0.15f * MOB_PI;
}

static void part_pose(const MobPart *p, const Mob *m, f32 rot[3])
{
	const PetPose *pose = pet_pose(p, m);
	part_pose_plain(p, m, rot);
	if (m->kind == MOB_WITHER) {
		int i = (int)(p - wither_parts);
		if (i == 1) rot[0] = (0.065f + 0.05f * cosf(m->age * 0.1f)) * MOB_PI;
		if (i == 5) rot[0] = (0.265f + 0.1f * cosf(m->age * 0.1f)) * MOB_PI;
		if (i == 7 || i == 8) {
			const MobBoss *b = mobs_boss_state(m);
			rot[0] = b->heads[i - 7][1] * MOB_PI / 180.0f;
			rot[1] = wrap_angle(b->heads[i - 7][0] * MOB_PI / 180.0f + m->body_yaw);
			rot[2] = 0.0f;
		}
	}
	/* a pitch of -1 moves the part and leaves its angle alone */
	if (pose && pose->pitch != -1.0f) {
		rot[0] = pose->pitch;
		rot[1] = rot[2] = 0.0f;
	}
	/* EntityWolf.getInterestedAngle: a begging wolf tilts its head */
	if (m->kind == MOB_WOLF && p->anim == MA_HEAD) rot[2] += m->beg * 0.15f * MOB_PI;
	if (m->kind == MOB_WOLF && m->shaking) rot[2] += wolf_shake(m, p);
}

/* The upright mobs that ride something: a cart, a spider or a chicken. */
static int mob_sits(const Mob *m)
{
	int i;
	if (m->kind != MOB_ZOMBIE && m->kind != MOB_SKELETON && m->kind != MOB_PIGZOMBIE && m->kind != MOB_CREEPER) return 0;
	if (m->seat || (m->glue && m->glue_kind == MOB_SPIDER)) return m->kind != MOB_CREEPER;
	if (m->kind != MOB_ZOMBIE || !mobs_is_baby(m) || m->lift < 0.5f) return 0;
	for (i = 0; i < MOB_MAX; ++i)
		if (mobs[i].active && mobs[i].glue == m - mobs + 1) return 1;
	return 0;
}

static void part_pose_plain(const MobPart *p, const Mob *m, f32 rot[3])
{
	static const f32 spider_offsets[4] = { 0.0f, MOB_PI, MOB_HALF_PI, 3.0f * MOB_HALF_PI };
	f32 amt = m->walk_amount, phase = m->walk * 0.6662f, air = m->air;
	f32 swing = cosf(phase + (p->phase ? MOB_PI : 0.0f));
	int k;
	for (k = 0; k < 3; ++k) rot[k] = p->rot[k];
	switch (p->anim) {
	case MA_HEAD:
		rot[0] += m->head_pitch;
		rot[1] += m->head_yaw;
		if (m->kind == MOB_SHEEP && m->graze_time > 0.0f) {
			/* EntitySheep.getHeadRotationAngleX: nodding as it chews */
			f32 left = m->graze_time;
			rot[0] = left > 4.0f && left <= 36.0f ? 0.62831855f + 0.21991149f * sinf((left - 4.0f) / 32.0f * 28.7f) : 0.62831855f;
		}
		break;
	case MA_WITCH_NOSE: {
		/* ModelWitch: a slow wiggle, each at its own pace; pulled up out of the way of the bottle while drinking */
		f32 pace = 0.01f * (f32)((m - mobs) % 10);
		rot[0] = m->drink ? -0.9f : sinf(m->age * pace) * 4.5f * MOB_PI / 180.0f;
		rot[2] = cosf(m->age * pace) * 2.5f * MOB_PI / 180.0f;
		break;
	}
	case MA_LEG: {
		/* Vanilla legs keep their stride while a mob is hit, falls or is thrown; they only stop swinging as the limb swing amount fades. A tuck that moved both legs of a biped the same way was not vanilla. */
		rot[0] += swing * MOB_LEG_SWING * amt;
		if (mob_sits(m)) {
			/* ModelBiped.isRiding */
			rot[0] = -1.2566371f;
			rot[1] = p->pivot[0] < 0.0f ? 0.31415927f : -0.31415927f;
		}
		break;
	}
	case MA_ARM:
		rot[0] += swing * MOB_ARM_SWING * amt;
		if (mob_sits(m)) rot[0] -= 0.62831855f;
		break;
	case MA_RAISE: {
		/* ModelZombie arms: straight out, 0.1 rad apart, with the idle sway every biped arm has. A melee hit swings them down for six ticks. */
		f32 side = p->pivot[0] < 0.0f ? 1.0f : -1.0f;
		f32 hit = m->attack_cd > 14.0f ? sinf((20.0f - m->attack_cd) / 6.0f * MOB_PI) : 0.0f;
		f32 hit2 = m->attack_cd > 14.0f ? sinf((1.0f - (1.0f - (20.0f - m->attack_cd) / 6.0f) * (1.0f - (20.0f - m->attack_cd) / 6.0f)) * MOB_PI) : 0.0f;
		rot[0] += -MOB_HALF_PI - (hit * 1.2f - hit2 * 0.4f) + side * sinf(m->age * 0.067f) * 0.05f;
		rot[1] += -side * (0.1f - hit * 0.6f);
		rot[2] += side * (cosf(m->age * 0.09f) * 0.05f + 0.05f);
		break;
	}
	case MA_AIM: break;
	case MA_SQUID_TENTACLE: rot[0] = m->sq_tentacle; break;
	case MA_HALF_LEG: rot[0] += cosf(phase + (p->phase ? MOB_PI : 0.0f)) * 1.4f * amt * 0.5f; break;
	case MA_GOLEM_LEG: rot[0] += (p->phase ? 1.5f : -1.5f) * golem_wave(m->walk, 13.0f) * amt; break;
	case MA_GOLEM_ARM: {
		/* ModelIronGolem.setLivingAnimations: arms counter-swing with the legs, or raise and drop through ten ticks while the golem attacks. */
		f32 side = p->phase ? -1.0f : 1.0f;
		if (m->attack_cd > 10.0f) rot[0] += -2.0f + 1.5f * golem_wave(20.0f - m->attack_cd, 10.0f);
		else if (m->rose_time > 0.0f) rot[0] += p->pivot[0] + p->min[0] < 0.0f ? -0.8f + 0.025f * golem_wave(m->rose_time, 70.0f) : 0.0f;
		else rot[0] += (-0.2f + side * 1.5f * golem_wave(m->walk, 13.0f)) * amt;
		break;
	}
	case MA_HORSE_HEAD:
		/* ModelHorse.setLivingAnimations: the head follows the look and nods with the stride once the horse moves above 0.2. */
		/* rearing lifts the head from 30 degrees to 15 and stops the nod */
		rot[0] += m->head_pitch + (1.0f - m->rear) * (amt > 0.2f ? cosf(m->walk * 0.4f) * 0.15f * amt : 0.0f) - 0.2617994f * m->rear;
		rot[0] += (2.18166f - rot[0]) * m->graze; /* grazing drops the head to 125 degrees */
		rot[1] += m->head_yaw * (1.0f - m->graze);
		break;
	case MA_HORSE_BAG: rot[0] += (p->phase ? -0.16f : 0.16f) * cosf(m->walk * 0.6662f + MOB_PI) * amt; break;
	case MA_HORSE_BODY:
	case MA_HORSE_SADDLE:
		rot[0] += -0.7853982f * m->rear;
		break;
	case MA_HORSE_STIRRUP:
		if (m == mobs_ridden_horse()) {
			rot[0] = -1.0471976f;
		} else {
			rot[0] = amt / 3.0f;
			rot[2] = (p->phase ? -amt : amt) / 5.0f;
		}
		break;
	case MA_HORSE_REIN:
		rot[0] += m->head_pitch + (amt > 0.2f ? cosf(m->walk * 0.4f) * 0.15f * amt : 0.0f);
		rot[1] += m->head_yaw;
		break;
	case MA_HORSE_TAIL:
		rot[0] += fminf(0.0f, -1.3089f + 1.5f * amt);
		if (m->swish > 0.0f) rot[1] += cosf(m->age * 0.7f); /* the swish sweeps the tail side to side */
		break;
	/* ModelHorse.setLivingAnimations: the walk, blended towards the rearing pose. A lower leg turns relative to its upper one. */
	case MA_HORSE_HIND: {
		f32 half = cosf(phase) * 0.5f * amt;
		rot[0] += 0.2617994f * m->rear + (1.0f - m->rear) * (p->phase ? -half : half);
		break;
	}
	case MA_HORSE_HIND_LOW: {
		f32 half = cosf(phase) * 0.5f * amt, upper = p->phase ? -half : half;
		rot[0] += -0.34906584f * m->rear - (1.0f - m->rear) * fmaxf(0.0f, -upper);
		break;
	}
	case MA_HORSE_FRONT:
	case MA_HORSE_FRONT_LOW: {
		/* rearing, the forelegs paw at the air */
		f32 side = p->phase ? -1.0f : 1.0f, wave = cosf(m->age * 0.6f + MOB_PI) * side, walk = 1.0f - m->rear;
		f32 swing_f = -cosf(phase) * 0.8f * amt * side, half = -cosf(phase) * 0.5f * amt * side;
		f32 upper = (-1.0471976f + wave) * m->rear + swing_f * walk;
		if (p->anim == MA_HORSE_FRONT) rot[0] += upper;
		else rot[0] += MOB_PI * fmaxf(0.0f, 0.2f + wave * 0.2f) * m->rear + walk * (swing_f + fmaxf(0.0f, half) - upper);
		break;
	}
	case MA_GHAST_TENTACLE: rot[0] = 0.2f * sinf(m->age * 0.3f + (f32)p->phase) + 0.4f; break;
	case MA_SNOW_BODY: rot[1] += m->head_yaw * 0.25f; break;
	case MA_SNOW_ARM: rot[1] += (p->phase ? MOB_PI : 0.0f) + m->head_yaw * 0.25f; break;
	case MA_BAT_HEAD:
		if (m->hanging) {
			rot[0] += m->head_pitch;
			rot[1] += MOB_PI - m->head_yaw;
			rot[2] += MOB_PI;
		} else {
			rot[0] += m->head_pitch;
			rot[1] += m->head_yaw;
		}
		break;
	case MA_BAT_BODY: rot[0] = m->hanging ? MOB_PI : 0.7853982f + cosf(m->age * 0.1f) * 0.15f; break;
	case MA_BAT_WING:
	case MA_BAT_TIP: {
		/* ModelBat: hanging, the wings fold against the body; flying, they beat with the tips following at half the swing. */
		f32 side = p->phase ? -1.0f : 1.0f, beat = cosf(m->age * 1.3f) * MOB_PI * 0.25f;
		if (p->anim == MA_BAT_WING) {
			if (m->hanging) {
				rot[0] = -0.15707964f;
				rot[1] = -1.2566371f * side;
			} else {
				rot[1] = beat * side;
			}
		} else {
			rot[1] = m->hanging ? -1.7278761f * side : beat * 0.5f * side;
		}
		break;
	}
	case MA_WING: {
		/* Wings lift out while airborne, on top of the flap. */
		f32 side = p->phase ? -1.0f : 1.0f;
		rot[2] += side * (0.3f * sinf(phase) * amt + 0.8f * air);
		break;
	}
	case MA_SPIDER_LEG: {
		/* Leg group from the pivot depth, side sign from the pivot x. Matches the spider setRotationAngles pattern. */
		int group = 2 - p->pivot[2];
		f32 sign = p->pivot[0] < 0 ? 1.0f : -1.0f;
		f32 wave_y = -cosf(2.0f * phase + spider_offsets[group]) * 0.4f * amt;
		f32 wave_z = fabsf(sinf(phase + spider_offsets[group])) * 0.4f * amt;
		rot[1] += sign * wave_y;
		rot[2] += sign * wave_z;
		break;
	}
	case MA_WOLF_TAIL:
		/* Tail angle from EntityWolf.getTailRotation: high when angry, and a tamed wolf's sinks as it is hurt. The walking wag is about Y. */
		rot[0] += m->anger > 0.0f ? 1.5393804f : m->tame ? (0.55f - (20.0f - m->health) * 0.02f) * MOB_PI : 0.62831855f;
		if (m->anger <= 0.0f && !m->sitting) rot[1] += cosf(phase) * MOB_LEG_SWING * amt;
		break;
	case MA_OCELOT_LEG:
		rot[0] += cosf(phase + (p->phase == 2 ? MOB_PI + 0.3f : (p->phase ? MOB_PI : 0.0f))) * amt;
		break;
	case MA_OCELOT_TAIL:
		rot[0] = p->phase ? 1.7278761f + 0.47123894f * cosf(m->walk) * amt : 0.9f;
		break;
	case MA_ENDERMAN_ARM:
		/* ModelEnderman.isCarrying: the arms come forward under the block */
		if (m->carried) { rot[0] += -0.5f; rot[2] += p->phase ? 0.05f : -0.05f; break; }
		rot[0] += fmaxf(-0.4f, fminf(0.4f, cosf(phase + (p->phase ? MOB_PI : 0.0f)) * 0.5f * amt));
		break;
	case MA_ENDERMAN_LEG:
		rot[0] += fmaxf(-0.4f, fminf(0.4f, cosf(phase + (p->phase ? MOB_PI : 0.0f)) * 0.7f * amt));
		break;
	case MA_SILVERFISH_SEGMENT:
	case MA_SILVERFISH_PLATE: {
		int section = silverfish_section(p);
		f32 wave = m->age * 0.9f + section * 0.15f * MOB_PI;
		f32 distance = fabsf((f32)section - 2.0f);
		rot[1] += cosf(wave) * MOB_PI * 0.05f * (1.0f + distance);
		break;
	}
	default: break;
	}
}

/* Pivot of one part for the mob's pose. A hanging bat moves its head and wing pivots. */
static void part_pivot(const MobPart *p, const Mob *m, f32 out[3])
{
	int k;
	for (k = 0; k < 3; ++k) out[k] = p->pivot[k];
	{
		const PetPose *pose = pet_pose(p, m);
		if (pose) {
			for (k = 0; k < 3; ++k) out[k] = pose->pivot[k];
			return;
		}
	}
	if (m->kind == MOB_WITHER && p == &wither_parts[5]) {
		f32 ribs = (0.065f + 0.05f * cosf(m->age * 0.1f)) * MOB_PI;
		out[1] = 6.9f + cosf(ribs) * 10.0f;
		out[2] = -0.5f + sinf(ribs) * 10.0f;
	}
	if (m->kind == MOB_HORSE && p->anim == MA_HORSE_HEAD) out[1] += 7.0f * m->graze;
	if (m->kind == MOB_SHEEP && p->anim == MA_HEAD && m->graze_time > 0.0f) {
		f32 left = m->graze_time;
		out[1] += 9.0f * (left < 4.0f ? left / 4.0f : left > 36.0f ? (40.0f - left) / 4.0f : 1.0f);
	}
	if (m->kind == MOB_HORSE && p->anim == MA_HORSE_BAG) {
		out[1] += 2.5f * m->rear;
		out[2] += 5.0f * m->rear;
	}
	if (m->kind == MOB_HORSE && m->rear > 0.0f && !p->parent) {
		/* rearing: the head, forelegs, tail and saddle shift with the tipping body */
		f32 r = m->rear;
		switch (p->anim) {
		case MA_HORSE_HEAD:
		case MA_HORSE_REIN:
			out[1] = 4.0f - 10.0f * r;
			out[2] = -10.0f + 9.0f * r;
			break;
		case MA_HORSE_FRONT:
			out[1] = 9.0f - 11.0f * r;
			out[2] = -8.0f + 6.0f * r;
			break;
		case MA_HORSE_TAIL:
			out[1] = 3.0f + 6.0f * r;
			out[2] = 14.0f + 4.0f * r;
			break;
		case MA_HORSE_SADDLE:
		case MA_HORSE_STIRRUP:
			out[1] += (0.5f - 2.0f) * r;
			out[2] += (11.0f - 2.0f) * r;
			break;
		default:
			break;
		}
		return;
	}
	if (p->anim == MA_MAGMA_SLICE) {
		/* ModelMagmaCube: the slices part by 1.7 pixels per slice from the middle as the cube stretches. */
		out[1] = -(4.0f - (f32)p->phase) * fmaxf(m->squish, 0.0f) * 1.7f;
		return;
	}
	if (p->anim == MA_BLAZE_ROD) {
		/* ModelBlaze.setRotationAngles: rods 0 to 3 turn one way on a ring of 9, 4 to 7 the other on 7, 8 to 11 on 5, each bobbing on a cosine. */
		f32 age = m->age, angle;
		int i = p->phase, ring = i < 4 ? 0 : (i < 8 ? 1 : 2), n = i - ring * 4;
		if (ring == 0) {
			angle = age * MOB_PI * -0.1f + (f32)n * MOB_HALF_PI;
			out[1] = -2.0f + cosf(((f32)(i * 2) + age) * 0.25f);
			out[0] = cosf(angle) * 9.0f;
			out[2] = sinf(angle) * 9.0f;
		} else if (ring == 1) {
			angle = 0.7853982f + age * MOB_PI * 0.03f + (f32)n * MOB_HALF_PI;
			out[1] = 2.0f + cosf(((f32)(i * 2) + age) * 0.25f);
			out[0] = cosf(angle) * 7.0f;
			out[2] = sinf(angle) * 7.0f;
		} else {
			angle = 0.47123894f + age * MOB_PI * -0.05f + (f32)n * MOB_HALF_PI;
			out[1] = 11.0f + cosf(((f32)i * 1.5f + age) * 0.5f);
			out[0] = cosf(angle) * 5.0f;
			out[2] = sinf(angle) * 5.0f;
		}
		return;
	}
	if (p->anim == MA_SNOW_ARM) {
		/* The arms swing round the body with its yaw. */
		f32 body = m->head_yaw * 0.25f, side = p->phase ? -1.0f : 1.0f;
		out[0] = side * cosf(body) * 5.0f;
		out[2] = -side * sinf(body) * 5.0f;
		return;
	}
	if (m->kind != MOB_BAT || !m->hanging) return;
	if (p->anim == MA_BAT_HEAD && !p->parent) {
		out[1] = -2.0f;
	} else if (p->anim == MA_BAT_WING) {
		out[0] = p->phase ? 3.0f : -3.0f;
		out[2] = 3.0f;
	}
}

/* Rotates v about X, then Y, then Z, as the vanilla model matrix does. */
static void rotate_xyz(f32 v[3], const f32 rot[3])
{
	f32 y1 = v[1] * cosf(rot[0]) - v[2] * sinf(rot[0]), z1 = v[1] * sinf(rot[0]) + v[2] * cosf(rot[0]);
	f32 x2 = v[0] * cosf(rot[1]) + z1 * sinf(rot[1]), z2 = -v[0] * sinf(rot[1]) + z1 * cosf(rot[1]);
	v[0] = x2 * cosf(rot[2]) - y1 * sinf(rot[2]);
	v[1] = x2 * sinf(rot[2]) + y1 * cosf(rot[2]);
	v[2] = z2;
}

/* UV per face vertex, same rectangles and vertex order as the vanilla ModelBox and TexturedQuad. */
void model_box_uv(f32 u, f32 v, f32 w, f32 h, f32 d, int face, f32 tex_w, f32 tex_h, f32 uv[4][2])
{
	f32 u1, v1, u2, v2;
	switch (face) {
	case 0: u1 = u + d; v1 = v; u2 = u + d + w; v2 = v + d; break;
	case 1: u1 = u + d + w; v1 = v + d; u2 = u + d + 2.0f * w; v2 = v; break;
	case 2: u1 = u + d; v1 = v + d; u2 = u + d + w; v2 = v + d + h; break;
	case 3: u1 = u + 2.0f * d + w; v1 = v + d; u2 = u + 2.0f * d + 2.0f * w; v2 = v + d + h; break;
	case 4: u1 = u; v1 = v + d; u2 = u + d; v2 = v + d + h; break;
	default: u1 = u + d + w; v1 = v + d; u2 = u + 2.0f * d + w; v2 = v + d + h; break;
	}
	uv[0][0] = u2 / tex_w; uv[0][1] = v1 / tex_h;
	uv[1][0] = u1 / tex_w; uv[1][1] = v1 / tex_h;
	uv[2][0] = u1 / tex_w; uv[2][1] = v2 / tex_h;
	uv[3][0] = u2 / tex_w; uv[3][1] = v2 / tex_h;
}

static void part_face_uv(const MobPart *p, int face, f32 tex_w, f32 tex_h, f32 uv[4][2])
{
	model_box_uv(p->uv[0], p->uv[1], p->size[0], p->size[1], p->size[2], face, tex_w, tex_h, uv);
}

/* Emits the six faces of one box, rotated and placed in the world. */
static int part_is_head(const MobModel *model, const MobPart *p)
{
	for (;;) {
		if (p->anim == MA_HEAD || p->anim == MA_HORSE_HEAD) return 1;
		if (!p->parent) return 0;
		p = &model->parts[p->parent - 1];
	}
}

/* The ModelQuadruped, ModelChicken and ModelBiped child render: the head keeps its size and sits lower and nearer the body (a zombie's at three quarters), the rest shrinks to half about the feet. Villagers and horses scale as a whole instead. */
static void baby_adjust(const Mob *m, const MobModel *model, const MobPart *p, f32 local[3])
{
	int head = part_is_head(model, p), k;
	if (m->kind == MOB_HORSE) {
		/* ModelHorse.render: the legs scale to 0.75 in height, the body to half and the head to five eighths, each moved to meet the others */
		f32 s = 0.5f + 0.5f * fminf(fmaxf(1.0f + m->grow_age / 24000.0f, 0.0f), 1.0f), h = 0.5f + s * s * 0.5f;
		const MobPart *root = p;
		while (root->parent) root = &model->parts[root->parent - 1];
		if (root->anim == MA_HORSE_HIND || root->anim == MA_HORSE_FRONT) {
			local[0] *= s;
			local[1] = (local[1] + 15.2f * (1.0f - s)) * (0.5f + 0.5f * s);
			local[2] *= s;
		} else if (root->anim == MA_HORSE_HEAD) {
			local[1] = (local[1] + (1.0f - s) * (14.4f * m->graze + 21.6f * (1.0f - m->graze))) * h;
			local[2] = (local[2] + (1.0f - s) * 2.4f * m->graze) * h;
			local[0] *= h;
		} else {
			local[1] = (local[1] + 21.6f * (1.0f - s)) * s;
			local[0] *= s;
			local[2] *= s;
		}
		return;
	}
	switch (m->kind) {
	case MOB_PIG:
	case MOB_COW:
	case MOB_MUSHROOM_COW:
	case MOB_SHEEP:
	case MOB_CHICKEN:
		if (head) {
			local[1] += m->kind == MOB_PIG ? 4.0f : (m->kind == MOB_CHICKEN ? 5.0f : 8.0f);
			local[2] += m->kind == MOB_CHICKEN ? 2.0f : 4.0f;
			return;
		}
		break;
	case MOB_WOLF:
		if (head) {
			local[1] += 5.0f;
			local[2] += 2.0f;
			return;
		}
		break;
	case MOB_OCELOT:
		if (head) {
			local[1] += 10.0f;
			local[2] += 4.0f;
			for (k = 0; k < 3; ++k) local[k] *= 0.75f;
			return;
		}
		break;
	case MOB_ZOMBIE:
	case MOB_PIGZOMBIE:
		if (head) {
			local[1] += 16.0f;
			for (k = 0; k < 3; ++k) local[k] *= 0.75f;
			return;
		}
		break;
	default:
		return;
	}
	local[1] += 24.0f;
	for (k = 0; k < 3; ++k) local[k] *= 0.5f;
}

static int charge_pass; /* 1 + the texture of the shell being drawn, for a charged creeper or an armoured wither */
static f32 shell_scale = 1.0f; /* about the model origin */

static void emit_part(const Mob *m, const MobModel *model, const MobPart *p, f32 scale, f32 ms, f32 mc, const GXColor colours[6])
{
	f32 rot[3], pivot[3], lo[3], hi[3], world[8][3];
	f32 sx, cx, sy, cy, sz, cz;
	int c, k, face, i;
	part_pose(p, m, rot);
	part_pivot(p, m, pivot);
	for (k = 0; k < 3; ++k) {
		f32 shell = charge_pass && m->kind == MOB_CREEPER ? 2.0f : 0.0f;
		lo[k] = p->min[k] - p->grow - shell;
		hi[k] = p->min[k] + p->size[k] + p->grow + shell;
		if (p->scale != 0.0f) {
			lo[k] *= p->scale;
			hi[k] *= p->scale;
		}
	}
	if (p->anim == MA_SILVERFISH_SEGMENT || p->anim == MA_SILVERFISH_PLATE) {
		int section = silverfish_section(p);
		f32 wave = m->age * 0.9f + section * 0.15f * MOB_PI;
		pivot[0] += sinf(wave) * MOB_PI * 0.2f * fabsf((f32)section - 2.0f);
	}
	sx = sinf(rot[0]); cx = cosf(rot[0]);
	sy = sinf(rot[1]); cy = cosf(rot[1]);
	sz = sinf(rot[2]); cz = cosf(rot[2]);
	for (c = 0; c < 8; ++c) {
		f32 x = ((c & 1) != 0) != (p->mirror != 0) ? hi[0] : lo[0];
		f32 y = (c & 2) ? hi[1] : lo[1];
		f32 z = (c & 4) ? hi[2] : lo[2];
		f32 y1 = y * cx - z * sx, z1 = y * sx + z * cx;
		f32 x2 = x * cy + z1 * sy, z2 = -x * sy + z1 * cy;
		f32 x3 = x2 * cz - y1 * sz, y3 = x2 * sz + y1 * cz;
		f32 local[3];
		const MobPart *up = p;
		local[0] = x3 + pivot[0];
		local[1] = y3 + pivot[1];
		local[2] = z2 + pivot[2];
		while (up->parent) {
			f32 prot[3], ppivot[3];
			int k2;
			up = &model->parts[up->parent - 1];
			part_pose(up, m, prot);
			part_pivot(up, m, ppivot);
			rotate_xyz(local, prot);
			for (k2 = 0; k2 < 3; ++k2) local[k2] += ppivot[k2];
		}
		if (mobs_is_baby(m)) baby_adjust(m, model, p, local);
		if (shell_scale != 1.0f) {
			for (k = 0; k < 3; ++k) local[k] *= shell_scale;
			local[1] -= 0.16f;
		}
		mob_point(m, model, scale, ms, mc, local, world[c]);
	}
	for (face = 0; face < 6; ++face) {
		f32 uv[4][2];
		part_face_uv(p, face, model->tex_w ? (f32)model->tex_w : 64.0f, (f32)model->tex_h, uv);
		for (i = 0; i < 4; ++i) {
			int corner = model_box_corners[face][i];
			world_vertex(world[corner][0], world[corner][1], world[corner][2]);
			GX_Color4u8(colours[face].r, colours[face].g, colours[face].b, colours[face].a);
			GX_TexCoord2f32(uv[i][0], uv[i][1]);
		}
	}
}

/* Head pivot height above the feet in blocks, used for the look pitch. */
f32 mobs_head_height(u8 kind)
{
	const MobModel *model = &mob_models[kind];
	f32 scale = kind == MOB_CAVE_SPIDER ? 0.7f : 1.0f;
	int i;
	for (i = 0; i < model->count; ++i) {
		if (model->parts[i].anim == MA_HEAD || model->parts[i].anim == MA_HORSE_HEAD) return (model->ground - model->parts[i].pivot[1]) * MOB_UNIT * scale;
	}
	return 0.0f;
}

/* A horse draws all its parts again with its markings and its armour over the coat, and a tamed wolf again with its collar. Other models split their parts between the passes. */
static int part_in_pass(const Mob *m, const MobPart *p, int pass)
{
	if (m->kind == MOB_HORSE) {
		int long_ears = m->horse_type == HORSE_DONKEY || m->horse_type == HORSE_MULE;
		/* saddle and reins wear only the coat sheet */
		if (p->overlay == 2 || p->overlay == 3) return pass == 0 && m->saddled && (p->overlay == 2 || m == mobs_ridden_horse());
		if (p->overlay == 4) return !long_ears;
		if (p->overlay == 5) return long_ears;
		if (p->overlay == 6) return pass == 0 && m->pack;
		return 1;
	}
	if (m->kind == MOB_WOLF && pass) return 1;
	return p->overlay == pass;
}

/* One GX batch per texture: the main pass or the overlay pass of a mob. */
static void draw_mob_pass(const Mob *m, const MobModel *model, int overlay, f32 scale, f32 ms, f32 mc, const GXColor colours[6])
{
	const MobPart *parts = model->parts;
	int i, boxes = 0;
	for (i = 0; i < model->count; ++i) {
		if (part_in_pass(m, &parts[i], overlay)) ++boxes;
	}
	if (!boxes || (overlay && ((m->kind == MOB_SHEEP && m->sheared) || (m->kind == MOB_PIG && !m->saddled) || (m->kind == MOB_WOLF && !m->tame)))) return;
	{
		int texture = overlay ? model->overlay_texture : model->texture;
		if (m->kind == MOB_GHAST && !overlay && m->charging) texture = MOBTEX_GHAST_SHOOTING;
		if (m->kind == MOB_HORSE) {
			if (overlay == 2) texture = MOBTEX_BARDING_IRON + (m->horse_armour - 1) % 3;
			else texture = overlay ? MOBTEX_HORSE_MARK_WHITE + (m->marking > 0 ? m->marking - 1 : 0) : MOBTEX_HORSE_WHITE + (m->variant < 7 ? m->variant : 0);
			if (!overlay && m->horse_type) texture = m->horse_type == HORSE_DONKEY ? MOBTEX_DONKEY : m->horse_type == HORSE_MULE ? MOBTEX_MULE : m->horse_type == HORSE_ZOMBIE ? MOBTEX_UNDEAD_ZOMBIE : MOBTEX_UNDEAD_SKELETON;
		}
		if (m->kind == MOB_WOLF && !overlay) texture = m->anger > 0.0f ? MOBTEX_WOLF_ANGRY : (m->tame ? MOBTEX_WOLF_TAME : MOBTEX_WOLF);
		if (m->kind == MOB_OCELOT && m->tame && m->variant >= 1 && m->variant <= 3) texture = MOBTEX_CAT_BLACK + m->variant - 1;
		if (m->kind == MOB_SKELETON && m->variant == 1) texture = MOBTEX_WITHER_SKELETON;
		if (m->kind == MOB_VILLAGER) texture = m->variant < 5 ? MOBTEX_FARMER + m->variant : MOBTEX_VILLAGER;
		if (m->kind == MOB_WITHER && m->born_time > 0.0f && (m->born_time > 80.0f || (int)(m->born_time / 5.0f) % 2 != 1)) texture = MOBTEX_WITHER_BORN;
		if (charge_pass) texture = charge_pass - 1;
		GX_LoadTexObj(&mob_tex[texture], GX_TEXMAP0);
	}
	GX_Begin(GX_QUADS, GX_VTXFMT6, boxes * 24);
	for (i = 0; i < model->count; ++i) {
		if (part_in_pass(m, &parts[i], overlay)) emit_part(m, model, &parts[i], scale, ms, mc, colours);
	}
	GX_End();
}

/* The body roll of a mob: RenderLivingBase.rotateCorpse tips a dying mob 90 degrees over its death fall, and the iron golem rocks 6.5 degrees as it walks. */
static f32 mob_roll_of(const Mob *m)
{
	if (m->dying) {
		f32 fall = sqrtf(fmaxf(m->death_time - 1.0f, 0.0f) / MOB_DEATH_TICKS * 1.6f);
		return (fall > 1.0f ? 1.0f : fall) * MOB_HALF_PI;
	}
	if (m->kind == MOB_IRON_GOLEM && m->walk_amount >= 0.01f) return 0.11344640f * golem_wave(m->walk + 6.0f, 13.0f);
	return 0.0f;
}

static int portrait; /* drawing for the horse screen, which has no world light */

static int mob_named(const Mob *m, const char *name)
{
	const char *own = m->name ? name_get(m->name) : NULL;
	return own && !strcmp(own, name);
}

/* The roll and height the mob is drawn at. RendererLivingEntity.rotateCorpse stands one called Dinnerbone or Grumm on its head. */
static void mob_tilt(const Mob *m)
{
	mob_offset_y = 0.0f;
	mob_roll = mob_roll_of(m);
	if (m->name && !portrait && (mob_named(m, "Dinnerbone") || mob_named(m, "Grumm"))) {
		mob_roll += MOB_PI;
		mob_offset_y = mobs_height((int)(m - mobs)) + 0.1f;
	}
}


/* ModelZombieVillager: a zombie's body under a villager's head and nose. */
static const MobPart zombie_villager_parts[] = {
	{ {0, 0, 0}, {-4, -10, -4}, {8, 10, 8}, {0, 32}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-1, -3, -6}, {2, 4, 2}, {24, 32}, MA_HEAD, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, 0, -2}, {8, 12, 4}, {16, 16}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {-5, 2, 0}, {-3, -2, -2}, {4, 12, 4}, {40, 16}, MA_RAISE, 1, 0, 0.0f, {0} },
	{ {5, 2, 0}, {-1, -2, -2}, {4, 12, 4}, {40, 16}, MA_RAISE, 0, 0, 0.0f, {0}, 1 },
	{ {-1.9f, 12.0f, 0.0f}, {-2, 0, -2}, {4, 12, 4}, {0, 16}, MA_LEG, 0, 0, 0.0f, {0} },
	{ {1.9f, 12.0f, 0.0f}, {-2, 0, -2}, {4, 12, 4}, {0, 16}, MA_LEG, 1, 0, 0.0f, {0}, 1 },
};
static const MobModel zombie_villager_model = MOB_MODEL(zombie_villager_parts, MOBTEX_ZOMBIE_VILLAGER, MOBTEX_ZOMBIE_VILLAGER, 64, 24);

static void draw_mob_armour(const Mob *m, f32 scale, f32 ms, f32 mc, const GXColor colours[6]);

/* RenderCreeper.getColorMultiplier and the extra pass RenderLivingBase draws for it: on every other tenth of the fuse the whole creeper is washed with unlit white, up to a fifth. */
static void draw_creeper_flash(const Mob *m, const MobModel *model, f32 scale, f32 ms, f32 mc)
{
	f32 flash = m->fuse / (MOB_FUSE_TICKS - 2.0f);
	GXColor white[6];
	int f, alpha = (int)(flash * 0.2f * 255.0f);
	if ((int)(flash * 10.0f) % 2 == 0 || alpha <= 0) return;
	if (alpha > 255) alpha = 255;
	for (f = 0; f < 6; ++f) white[f] = (GXColor){ 255, 255, 255, (u8)alpha };
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
	GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
	GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
	GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	draw_mob_pass(m, model, 0, scale, ms, mc, white);
	setup_mob_pipeline();
}

/* RenderCreeper.shouldRenderPass: a charged creeper wears a shell two pixels out, half grey, added to what is behind it and sliding a hundredth of the sheet a tick. */
static void draw_creeper_charge(const Mob *m, const MobModel *model, f32 scale, f32 ms, f32 mc)
{
	GXColor grey[6];
	Mtx slide;
	f32 shift = fmodf(m->age * 0.01f, 1.0f), across = m->kind == MOB_WITHER ? fmodf(cosf(m->age * 0.02f) * 3.0f, 1.0f) : shift;
	int f;
	for (f = 0; f < 6; ++f) grey[f] = (GXColor){ 128, 128, 128, 255 };
	guMtxTrans(slide, across, shift, 0.0f);
	GX_LoadTexMtxImm(slide, GX_TEXMTX0, GX_MTX2x4);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
	GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
	charge_pass = 1 + (m->kind == MOB_WITHER ? MOBTEX_WITHER_BORN : MOBTEX_CREEPER_ARMOR);
	if (m->kind == MOB_WITHER) shell_scale = 1.1f;
	draw_mob_pass(m, model, 0, scale, ms, mc, grey);
	charge_pass = 0;
	shell_scale = 1.0f;
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	setup_mob_pipeline();
}

static void draw_mob_inner(const Mob *m)
{
	const MobModel *model = m->kind == MOB_ZOMBIE && m->variant == 1 ? &zombie_villager_model : &mob_models[m->kind];
	GXColor light = light_color_at(floor_to_int(m->x), floor_to_int(m->y + 0.5f), floor_to_int(m->z));
	GXColor colours[6];
	f32 scale = 1.0f, ms = sinf(m->body_yaw), mc = cosf(m->body_yaw);
	int f;
	if (mob_fullbright[m->kind]) light = (GXColor){ 255, 255, 255, 255 };
	if (portrait) light = (GXColor){ 255, 255, 255, 255 };
	for (f = 0; f < 6; ++f) colours[f] = shade_colour(light, face_shades[face_shade[f]], 0xFFFFFF);
	if (m->kind == MOB_WOLF && m->wet) {
		/* EntityWolf.getShadingWhileWet */
		f32 wet = 0.75f + m->shake / 2.0f * 0.25f;
		for (f = 0; f < 6; ++f) {
			colours[f].r = (u8)(colours[f].r * wet);
			colours[f].g = (u8)(colours[f].g * wet);
			colours[f].b = (u8)(colours[f].b * wet);
		}
	}
	mob_scale_y = 1.0f;
	mob_tilt(m);
	if (m->hurt_time > 0.0f || m->dying) {
		/* The hurt flash is a colour tint: the lit colour is scaled down and red lifted, in one pass with no extra GX state. */
		for (f = 0; f < 6; ++f) {
			int r = colours[f].r * 7 / 10 + 76;
			colours[f].r = (u8)(r > 255 ? 255 : r);
			colours[f].g = (u8)(colours[f].g * 7 / 10);
			colours[f].b = (u8)(colours[f].b * 7 / 10);
		}
	}

	if (m->kind == MOB_SLIME || m->kind == MOB_MAGMA_CUBE) {
		/* RenderSlime.preRenderCallback: squash by f3 across and stretch by 1 / f3, both times the size. */
		f32 size = (f32)m->size, f2 = m->squish / (size * 0.5f + 1.0f), f3 = 1.0f / (f2 + 1.0f);
		scale = f3 * size;
		mob_scale_y = size / f3;
	}
	if (m->kind == MOB_VILLAGER) {
		/* RenderVillager.preRenderCallback */
		scale = mobs_is_baby(m) ? 0.46875f : 0.9375f;
		mob_scale_y = scale;
	}
	if (m->kind == MOB_WITCH) scale = 0.9375f; /* RenderWitch.preRenderCallback */
	if (m->kind == MOB_GIANT) scale = 6.0f; /* RenderGiantZombie */
	if (m->kind == MOB_ZOMBIE && m->cure_time > 0.0f) { ms = sinf(m->body_yaw + cosf(m->age * 3.25f) * 0.04f); mc = cosf(m->body_yaw + cosf(m->age * 3.25f) * 0.04f); } /* it shakes while the cure works */
	if (m->kind == MOB_WITHER) scale = 2.0f - fmaxf(m->born_time, 0.0f) / 220.0f * 0.5f; /* RenderWither */
	if (m->kind == MOB_SKELETON && m->variant == 1) scale = 1.2f; /* RenderSkeleton: the wither skeleton is 20 percent larger */
	if (m->kind == MOB_HORSE && (m->horse_type == HORSE_DONKEY || m->horse_type == HORSE_MULE)) {
		/* RenderHorse.preRenderCallback */
		scale = m->horse_type == HORSE_DONKEY ? 0.87f : 0.92f;
		mob_scale_y = scale;
	}
	if (m->kind == MOB_GHAST) {
		/* RenderGhast.preRenderCallback: the winding-up ghast stretches tall and thin from a body 4.5 blocks across. */
		f32 charge = m->attack_counter / 20.0f, f5;
		if (charge < 0.0f) charge = 0.0f;
		charge = 1.0f / (charge * charge * charge * charge * charge * 2.0f + 1.0f);
		f5 = (8.0f + charge) / 2.0f;
		scale = (8.0f + 1.0f / charge) / 2.0f;
		mob_scale_y = f5;
	}
	if (m->kind == MOB_BAT) {
		/* RenderBat: a third of the size, bobbing while it flies and a tenth lower while it hangs. */
		scale = 0.35f;
		mob_scale_y = 0.35f;
		mob_offset_y += m->hanging ? -0.1f : cosf(m->age * 0.3f) * 0.1f;
	}
	if (m->kind == MOB_CREEPER) {
		/* RenderCreeper.preRenderCallback: swell 1 + 0.4 f^4 across, 1 + 0.1 f^4 up, with a wobble that grows with the fuse. */
		f32 flash = m->fuse / (MOB_FUSE_TICKS - 2.0f), wobble = 1.0f + sinf(flash * 100.0f) * flash * 0.01f, swell;
		swell = flash < 0.0f ? 0.0f : flash > 1.0f ? 1.0f : flash;
		swell *= swell;
		swell *= swell;
		scale = (1.0f + swell * 0.4f) * wobble;
		mob_scale_y = (1.0f + swell * 0.1f) / wobble;
	}
	if (m->kind == MOB_OCELOT && m->tame) scale = 0.8f; /* RenderOcelot.preRenderCallback */
	if (m->kind == MOB_CAVE_SPIDER) {
		scale = 0.7f;
		mob_scale_y = 0.7f;
	} else if (mob_scale_y == 1.0f && scale != 1.0f && m->kind != MOB_BAT) {
		mob_scale_y = scale;
	}
	if (m->effect != 4 && m->invis_time <= 0.0f) draw_mob_pass(m, model, 0, scale, ms, mc, colours);
	if (m->kind == MOB_CREEPER) draw_creeper_flash(m, model, scale, ms, mc);
	if ((m->kind == MOB_CREEPER && m->variant) || (m->kind == MOB_WITHER && m->health <= 150.0f)) draw_creeper_charge(m, model, scale, ms, mc);
	if (m->kind == MOB_HORSE && !m->marking) {
		if (m->horse_armour) draw_mob_pass(m, model, 2, scale, ms, mc, colours);
		return;
	}
	if (mob_blend[m->kind]) {
		/* Translucent outer layer: blended over the body, no depth write. */
		GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
		GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
		GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
		draw_mob_pass(m, model, 1, scale, ms, mc, colours);
		GX_SetAlphaCompare(GX_GREATER, 127, GX_AOP_AND, GX_ALWAYS, 0);
		GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
		GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
		if (m->kind == MOB_HORSE && m->horse_armour) draw_mob_pass(m, model, 2, scale, ms, mc, colours);
		return;
	}
	if (m->kind == MOB_WOLF) {
		/* RenderWolf: the collar in its dye colour */
		u8 rgb[3];
		mobs_fleece_rgb(m->collar, rgb);
		for (f = 0; f < 6; ++f) {
			colours[f].r = (u8)(colours[f].r * rgb[0] / 255);
			colours[f].g = (u8)(colours[f].g * rgb[1] / 255);
			colours[f].b = (u8)(colours[f].b * rgb[2] / 255);
		}
	}
	if (m->kind == MOB_SHEEP) {
		/* RenderSheep: the fleece is drawn in its dye colour. */
		u8 rgb[3];
		mobs_fleece_rgb(m->color, rgb);
		if (mob_named(m, "jeb_")) {
			/* through all sixteen colours, 25 ticks for each */
			const int at = (int)m->age, dye = at / 25 + (int)(m - mobs);
			const f32 part = (f32)(at % 25) / 25.0f;
			u8 next[3];
			mobs_fleece_rgb(dye & 15, rgb);
			mobs_fleece_rgb((dye + 1) & 15, next);
			for (f = 0; f < 3; ++f) rgb[f] = (u8)(rgb[f] * (1.0f - part) + next[f] * part);
		}
		for (f = 0; f < 6; ++f) {
			colours[f].r = (u8)(colours[f].r * rgb[0] / 255);
			colours[f].g = (u8)(colours[f].g * rgb[1] / 255);
			colours[f].b = (u8)(colours[f].b * rgb[2] / 255);
		}
	}
	if (mob_glow[m->kind]) {
		GXColor bright = { 255, 255, 255, 255 };
		for (f = 0; f < 6; ++f) colours[f] = shade_colour(bright, 1.0f, 0xFFFFFF);
	}
	draw_mob_pass(m, model, 1, scale, ms, mc, colours);
	draw_mob_armour(m, scale, ms, mc, colours);
}

/* Small affine transform in model units, built like the GL matrix stack of the vanilla renderer: each call multiplies on the right. */
typedef struct {
	f32 r[3][3];
	f32 t[3];
} ModelXf;

static void xf_identity(ModelXf *x)
{
	int i, j;
	for (i = 0; i < 3; ++i) {
		for (j = 0; j < 3; ++j) x->r[i][j] = i == j ? 1.0f : 0.0f;
		x->t[i] = 0.0f;
	}
}

static void xf_translate(ModelXf *x, f32 tx, f32 ty, f32 tz)
{
	int i;
	for (i = 0; i < 3; ++i) x->t[i] += x->r[i][0] * tx + x->r[i][1] * ty + x->r[i][2] * tz;
}

static void xf_scale(ModelXf *x, f32 sx, f32 sy, f32 sz)
{
	int i;
	for (i = 0; i < 3; ++i) {
		x->r[i][0] *= sx;
		x->r[i][1] *= sy;
		x->r[i][2] *= sz;
	}
}

/* axis 0, 1, 2 for X, Y, Z; angle in radians. */
static void xf_rotate(ModelXf *x, int axis, f32 rad)
{
	f32 c = cosf(rad), s = sinf(rad), n[3][3];
	f32 q[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
	int i, j, k;
	if (axis == 0) {
		q[1][1] = c; q[1][2] = -s; q[2][1] = s; q[2][2] = c;
	} else if (axis == 1) {
		q[0][0] = c; q[0][2] = s; q[2][0] = -s; q[2][2] = c;
	} else {
		q[0][0] = c; q[0][1] = -s; q[1][0] = s; q[1][1] = c;
	}
	for (i = 0; i < 3; ++i) {
		for (j = 0; j < 3; ++j) {
			n[i][j] = 0.0f;
			for (k = 0; k < 3; ++k) n[i][j] += x->r[i][k] * q[k][j];
		}
	}
	for (i = 0; i < 3; ++i) {
		for (j = 0; j < 3; ++j) x->r[i][j] = n[i][j];
	}
}

typedef struct {
	const Mob *mob;
	const MobModel *model;
	ModelXf xf;
	f32 ms, mc;
} HeldCtx;

/* Flat item point to world: through the arm transform into model units, then model pixels to the world like any model point. */
static void held_point(const void *ctx, const f32 in[3], f32 out[3])
{
	const HeldCtx *h = (const HeldCtx *)ctx;
	f32 px[3];
	int i;
	for (i = 0; i < 3; ++i) px[i] = (h->xf.r[i][0] * in[0] + h->xf.r[i][1] * in[1] + h->xf.r[i][2] * in[2] + h->xf.t[i]) / MOB_UNIT;
	mob_point(h->mob, h->model, 1.0f, h->ms, h->mc, px, out);
}

/* The bow in a skeleton's right hand, as RenderBiped.renderEquippedItems: the arm's postRender, the hand offset, then the bow's own pose. */
static void draw_skeleton_bow(const Mob *m)
{
	const MobModel *model = &mob_models[m->kind];
	const MobPart *arm = NULL;
	HeldCtx h;
	FlatItem src;
	f32 rot[3];
	int i;
	for (i = 0; i < model->count; ++i) {
		if (model->parts[i].anim == MA_RAISE && model->parts[i].pivot[0] < 0.0f) {
			arm = &model->parts[i];
			break;
		}
	}
	if (!arm) return;
	part_pose(arm, m, rot);
	h.mob = m;
	h.model = model;
	h.ms = sinf(m->body_yaw);
	h.mc = cosf(m->body_yaw);
	xf_identity(&h.xf);
	xf_translate(&h.xf, arm->pivot[0] * MOB_UNIT, arm->pivot[1] * MOB_UNIT, arm->pivot[2] * MOB_UNIT);
	xf_rotate(&h.xf, 2, rot[2]);
	xf_rotate(&h.xf, 1, rot[1]);
	xf_rotate(&h.xf, 0, rot[0]);
	xf_translate(&h.xf, -0.0625f, 0.4375f, 0.0625f);
	xf_translate(&h.xf, 0.0f, 0.125f, 0.3125f);
	xf_rotate(&h.xf, 1, -20.0f * MOB_PI / 180.0f);
	xf_scale(&h.xf, 0.625f, -0.625f, 0.625f);
	xf_rotate(&h.xf, 0, -100.0f * MOB_PI / 180.0f);
	xf_rotate(&h.xf, 1, 45.0f * MOB_PI / 180.0f);
	/* ItemRenderer.renderItem, which every held item goes through, third person included: 1.5 times up, turned 50 degrees about Y and 335 about Z, and the sprite's grip moved to the origin. */
	xf_scale(&h.xf, 1.5f, 1.5f, 1.5f);
	xf_rotate(&h.xf, 1, 50.0f * MOB_PI / 180.0f);
	xf_rotate(&h.xf, 2, 335.0f * MOB_PI / 180.0f);
	xf_translate(&h.xf, -0.9375f, -0.0625f, 0.0f);
	mob_scale_y = 1.0f;
	mob_tilt(m); /* or the bow would bob with the last bat drawn */
	flat_item_source(&src, ITEM_BOW, light_color_at(floor_to_int(m->x), floor_to_int(m->y + 0.5f), floor_to_int(m->z)));
	flat_item_stack(&src, ITEM_BOW, m->found[4].wear, 0, m->found[4].ench, GX_VTXFMT6, held_point, &h, 0);
}

/* A red mushroom sprite as vanilla renderBlockAsItem draws it: two crossed squares through the current matrix. */
static void draw_mushroom(const Mob *m, const MobModel *model, const FlatItem *src, const ModelXf *xf, f32 ms, f32 mc, GXColor colour)
{
	static const f32 d = 0.45f;
	static const f32 corners[2][4][2] = {
		{ { -d, -d }, { -d, -d }, { d, d }, { d, d } },
		{ { -d, d }, { -d, d }, { d, -d }, { d, -d } },
	};
	static const f32 tops[4] = { 0.5f, -0.5f, -0.5f, 0.5f };
	static const int u_side[4] = { 0, 0, 1, 1 };
	static const int v_side[4] = { 0, 1, 1, 0 };
	int q, k;
	for (q = 0; q < 2; ++q) {
		for (k = 0; k < 4; ++k) {
			f32 u[3] = { corners[q][k][0], tops[k], corners[q][k][1] }, v[3], px[3], out[3];
			int a;
			for (a = 0; a < 3; ++a) v[a] = xf->r[a][0] * u[0] + xf->r[a][1] * u[1] + xf->r[a][2] * u[2] + xf->t[a];
			for (a = 0; a < 3; ++a) px[a] = v[a] / MOB_UNIT;
			mob_point(m, model, 1.0f, ms, mc, px, out);
			world_vertex(out[0], out[1], out[2]);
			GX_Color4u8(colour.r, colour.g, colour.b, colour.a);
			GX_TexCoord2f32(atlas_u(src->tile, (f32)u_side[k], src->grid), atlas_v(src->tile, (f32)v_side[k], src->grid));
		}
	}
}

/* RenderMooshroom.renderEquippedItems: two red mushrooms on the back and one on the head. */
static void draw_mooshroom_mushrooms(const Mob *m)
{
	const MobModel *model = &mob_models[m->kind];
	const MobPart *head = NULL;
	GXColor light = light_color_at(floor_to_int(m->x), floor_to_int(m->y + 0.5f), floor_to_int(m->z));
	GXColor colour = shade_colour(light, face_shades[0], 0xFFFFFF);
	f32 ms = sinf(m->body_yaw), mc = cosf(m->body_yaw), rot[3];
	ModelXf xf;
	FlatItem src;
	int i;
	for (i = 0; i < model->count; ++i) {
		if (model->parts[i].anim == MA_HEAD) {
			head = &model->parts[i];
			break;
		}
	}
	mob_scale_y = 1.0f;
	mob_tilt(m);
	flat_item_source(&src, BLOCK_RED_MUSHROOM, light);
	GX_LoadTexObj(src.tex, GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT6, 24);
	xf_identity(&xf);
	xf_scale(&xf, 1.0f, -1.0f, 1.0f);
	xf_translate(&xf, 0.2f, 0.4f, 0.5f);
	xf_rotate(&xf, 1, 42.0f * MOB_PI / 180.0f);
	draw_mushroom(m, model, &src, &xf, ms, mc, colour);
	xf_translate(&xf, 0.1f, 0.0f, -0.6f);
	xf_rotate(&xf, 1, 42.0f * MOB_PI / 180.0f);
	draw_mushroom(m, model, &src, &xf, ms, mc, colour);
	if (head) {
		part_pose(head, m, rot);
		xf_identity(&xf);
		xf_translate(&xf, head->pivot[0] * MOB_UNIT, head->pivot[1] * MOB_UNIT, head->pivot[2] * MOB_UNIT);
		xf_rotate(&xf, 2, rot[2]);
		xf_rotate(&xf, 1, rot[1]);
		xf_rotate(&xf, 0, rot[0]);
		xf_scale(&xf, 1.0f, -1.0f, 1.0f);
		xf_translate(&xf, 0.0f, 0.75f, -0.2f);
		xf_rotate(&xf, 1, 12.0f * MOB_PI / 180.0f);
		draw_mushroom(m, model, &src, &xf, ms, mc, colour);
	}
	GX_End();
}

#include "boss_models.inc"

static void draw_mob(const Mob *m)
{
	if (m->kind == MOB_ENDER_DRAGON) draw_dragon(m);
	else if (m->kind == MOB_ENDER_CRYSTAL) draw_crystal(m);
	else draw_mob_inner(m);
}

/* Reach of a drawn mob from its feet, sideways and down, and up: more than any model of the ordinary size has, whatever its pose, death fall or swelling. */
#define MOB_VIEW_REACH 4.0f
#define MOB_VIEW_REACH_UP 5.0f

/* Near enough to draw and not clearly outside the view. The kinds with very large models are drawn wherever they are. */
static int mob_may_show(const ViewFrustum *frustum, const Mob *m)
{
	const f32 dx = m->x - player_x, dz = m->z - player_z;
	if (in_end() && (m->kind == MOB_ENDER_DRAGON || m->kind == MOB_ENDER_CRYSTAL)) {
		/* over the open they are seen for as far as the view goes. The dragon's box takes in its wings and neck, and the beam that feeds it. */
		const MobBoss *b = m->kind == MOB_ENDER_DRAGON ? mobs_boss_state(m) : NULL;
		const f32 reach = b ? 14.0f : 3.0f;
		f32 lo[3] = { m->x - reach, m->y - reach, m->z - reach }, hi[3] = { m->x + reach, m->y + reach, m->z + reach };
		if (dx * dx + dz * dz > 90.0f * 90.0f) return 0;
		if (b && b->crystal >= 0 && !m->dying && mobs[b->crystal].active) {
			const Mob *c = &mobs[b->crystal];
			lo[0] = fminf(lo[0], c->x); hi[0] = fmaxf(hi[0], c->x);
			lo[1] = fminf(lo[1], c->y); hi[1] = fmaxf(hi[1], c->y + 2.0f);
			lo[2] = fminf(lo[2], c->z); hi[2] = fmaxf(hi[2], c->z);
		}
		return box_in_view(frustum, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);
	}
	if (dx * dx + dz * dz > MOB_DRAW_RANGE * MOB_DRAW_RANGE) return 0;
	if (m->kind == MOB_GHAST || m->kind == MOB_GIANT || m->kind == MOB_WITHER || m->kind == MOB_ENDER_DRAGON || m->kind == MOB_ENDER_CRYSTAL || m->size > 2) return 1;
	return box_in_view(frustum, m->x - MOB_VIEW_REACH, m->x + MOB_VIEW_REACH, m->y - MOB_VIEW_REACH, m->y + MOB_VIEW_REACH_UP, m->z - MOB_VIEW_REACH, m->z + MOB_VIEW_REACH);
}

/* One flat strip of the lead between two points, widened by w. */
static void lead_quad(const f32 a[3], const f32 b[3], const f32 w[3], GXColor colour)
{
	static const f32 end[4] = { 0, 1, 1, 0 }, side[4] = { -1, -1, 1, 1 };
	int i;
	for (i = 0; i < 4; ++i) {
		const f32 *p = end[i] != 0.0f ? b : a;
		world_vertex(p[0] + w[0] * side[i], p[1] + w[1] * side[i], p[2] + w[2] * side[i]);
		GX_Color4u8(colour.r, colour.g, colour.b, colour.a);
		GX_TexCoord2f32(9.0f / 32.0f, 10.0f / 32.0f); /* one brown texel of the knot */
	}
}

#define LEAD_SEGMENTS 24
#define LEAD_HALF_WIDTH 0.02f

/* RenderLiving.func_110827_b: a brown cord of 24 pieces from the mob to the hand or fence, sagging by a parabola, and the knot on a fence. */
static void draw_lead(const Mob *m, int index)
{
	f32 from[3], to[3], last[3], next[3], across[3], up[3] = { 0.0f, LEAD_HALF_WIDTH, 0.0f }, len;
	GXColor light = light_color_at(floor_to_int(m->x), floor_to_int(m->y + 0.5f), floor_to_int(m->z)), lit, dim;
	int i, k;
	from[0] = m->x;
	from[1] = m->y + mobs_height(index) * 0.7f;
	from[2] = m->z;
	if (m->leash == LEASH_POST) {
		to[0] = (f32)m->post[0] + 0.5f;
		to[1] = (f32)m->post[1] + 0.625f;
		to[2] = (f32)m->post[2] + 0.5f;
	} else {
		/* the player's right hand */
		to[0] = player_x + sinf(yaw) * 0.4f - cosf(yaw) * 0.3f;
		to[1] = player_y - 0.55f;
		to[2] = player_z + cosf(yaw) * 0.4f + sinf(yaw) * 0.3f;
	}
	len = sqrtf((to[0] - from[0]) * (to[0] - from[0]) + (to[2] - from[2]) * (to[2] - from[2]));
	if (len < 0.01f) len = 0.01f;
	across[0] = -(to[2] - from[2]) / len * LEAD_HALF_WIDTH;
	across[1] = 0.0f;
	across[2] = (to[0] - from[0]) / len * LEAD_HALF_WIDTH;
	lit = shade_colour(light, 1.0f, 0xFFFFFF);
	dim = shade_colour(light, 0.7f, 0xFFFFFF);
	GX_LoadTexObj(&mob_tex[MOBTEX_LEAD_KNOT], GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT6, LEAD_SEGMENTS * 8);
	for (k = 0; k < 3; ++k) last[k] = from[k];
	for (i = 1; i <= LEAD_SEGMENTS; ++i) {
		f32 t = (f32)i / LEAD_SEGMENTS;
		for (k = 0; k < 3; ++k) next[k] = from[k] + (to[k] - from[k]) * (k == 1 ? (t * t + t) * 0.5f : t);
		lead_quad(last, next, across, i & 1 ? lit : dim);
		lead_quad(last, next, up, i & 1 ? lit : dim);
		for (k = 0; k < 3; ++k) last[k] = next[k];
	}
	GX_End();
	if (m->leash != LEASH_POST) return;
	{
		/* ModelLeashKnot: a 6 by 8 by 6 box on a 32 by 32 sheet */
		static const MobPart knot = { {0, 0, 0}, {-3, -6, -3}, {6, 8, 6}, {0, 0}, MA_NONE, 0, 0, 0.0f, {0} };
		int face, c;
		GX_Begin(GX_QUADS, GX_VTXFMT6, 24);
		for (face = 0; face < 6; ++face) {
			GXColor colour = shade_colour(light, face_shades[face_shade[face]], 0xFFFFFF);
			f32 uv[4][2];
			part_face_uv(&knot, face, 32.0f, 32.0f, uv);
			for (i = 0; i < 4; ++i) {
				c = model_box_corners[face][i];
				world_vertex((f32)m->post[0] + 0.5f + ((c & 1) ? 3.0f : -3.0f) / 16.0f, (f32)m->post[1] + 0.5f - ((c & 2) ? 2.0f : -6.0f) / 16.0f, (f32)m->post[2] + 0.5f + ((c & 4) ? 3.0f : -3.0f) / 16.0f);
				GX_Color4u8(colour.r, colour.g, colour.b, colour.a);
				GX_TexCoord2f32(uv[i][0], uv[i][1]);
			}
		}
		GX_End();
	}
}

/* The horse for its screen: at the overlay point x, y, z a block is unit across and up. It is pressed almost flat so perspective leaves it alone. */
void mobs_draw_portrait(int index, f32 x, f32 y, f32 z, f32 unit_x, f32 unit_y)
{
	Mob copy;
	Mtx view, scale, tilt;
	if (index < 0 || index >= MOB_MAX || !mobs[index].active || mobs[index].kind != MOB_HORSE) return;
	copy = mobs[index];
	copy.x = copy.y = copy.z = copy.lift = 0.0f;
	copy.body_yaw = 0.9f;
	copy.head_yaw = copy.head_pitch = copy.walk_amount = copy.air = copy.rear = copy.graze = copy.hurt_time = copy.swish = 0.0f;
	copy.dying = 0;
	guMtxScale(scale, unit_x, unit_y, unit_x * 0.05f);
	guMtxRotDeg(tilt, 'x', 8.0f);
	guMtxConcat(scale, tilt, view);
	guMtxTransApply(view, view, x, y, z);
	setup_mob_pipeline();
	GX_SetFog(GX_FOG_NONE, 0.0f, 0.0f, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
	GX_LoadPosMtxImm(view, GX_PNMTX0);
	portrait = 1;
	draw_mob_inner(&copy);
	portrait = 0;
}

/* RenderSpawner: the mob at 0.4375 of its size, turning, inside the cage. */
void mobs_draw_miniature(int kind, f32 x, f32 y, f32 z, f32 turn)
{
	Mob copy;
	Mtx view, place, scale, spin;
	f32 origin[3];
	int i;
	memset(&copy, 0, sizeof copy);
	copy.active = 1;
	copy.kind = (u8)kind;
	copy.size = 1;
	copy.health = 1.0f;
	guMtxScale(scale, 0.4375f, 0.4375f, 0.4375f);
	guMtxRotRad(spin, 'y', turn);
	guMtxConcat(spin, scale, place);
	for (i = 0; i < 3; ++i) origin[i] = draw_origin[i];
	guMtxTransApply(place, place, x - origin[0], y - origin[1], z - origin[2]);
	guMtxConcat(world_matrix, place, view);
	draw_origin[0] = draw_origin[1] = draw_origin[2] = 0.0f; /* the mob is drawn about its own middle */
	setup_mob_pipeline();
	GX_LoadPosMtxImm(view, GX_PNMTX0);
	portrait = 1;
	draw_mob_inner(&copy);
	portrait = 0;
	for (i = 0; i < 3; ++i) draw_origin[i] = origin[i];
	GX_LoadPosMtxImm(world_matrix, GX_PNMTX0);
}

static void draw_mob_weapon(const Mob *m);
static void draw_witch_potion(const Mob *m);

void mobs_draw(void)
{
	int i, pipeline = 0;
	ViewFrustum frustum;
	build_view_frustum(&frustum);
	for (i = 0; i < MOB_MAX; ++i) {
		if (!mobs[i].active || !mobs[i].leash) continue;
		if (!pipeline) {
			setup_mob_pipeline();
			pipeline = 1;
		}
		draw_lead(&mobs[i], i);
	}
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *m = &mobs[i];
		if (!m->active) continue;
		if (!mob_may_show(&frustum, m)) continue;
		if (!pipeline) {
			setup_mob_pipeline();
			pipeline = 1;
		}
		draw_mob(m);
		if (m->kind == MOB_WITHER || m->kind == MOB_ENDER_DRAGON) mobs_boss_seen(m);
	}
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *m = &mobs[i];
		if (!m->active || m->kind != MOB_SKELETON || m->variant == 1) continue; /* a wither skeleton has a sword, drawn below */
		if (!mob_may_show(&frustum, m)) continue;
		setup_mob_pipeline();
		draw_skeleton_bow(m);
		pipeline = 1;
	}
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *m = &mobs[i];
		int sipping = m->kind == MOB_WITCH && m->drink;
		if (!m->active || (!m->wield && !sipping)) continue;
		if (!mob_may_show(&frustum, m)) continue;
		setup_mob_pipeline();
		if (sipping) draw_witch_potion(m);
		else draw_mob_weapon(m);
		pipeline = 1;
	}
	for (i = 0; i < MOB_MAX; ++i) {
		const Mob *m = &mobs[i];
		if (!m->active || m->kind != MOB_MUSHROOM_COW) continue;
		if (!mob_may_show(&frustum, m)) continue;
		setup_mob_pipeline();
		draw_mooshroom_mushrooms(m);
		pipeline = 1;
	}
	if (pipeline) {
		GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
		GX_SetZCompLoc(GX_TRUE);
	}
}

/* ---- the player, ModelBiped with RenderPlayer's armour and held item ---- */

enum { PL_HEAD, PL_HAT, PL_BODY, PL_RIGHT_ARM, PL_LEFT_ARM, PL_RIGHT_LEG, PL_LEFT_LEG, PL_PARTS };
static const MobPart player_parts[PL_PARTS] = {
	{ {0, 0, 0}, {-4, -8, -4}, {8, 8, 8}, {0, 0}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {0, 0, 0}, {-4, -8, -4}, {8, 8, 8}, {32, 0}, MA_NONE, 0, 0, 0.5f, {0} },
	{ {0, 0, 0}, {-4, 0, -2}, {8, 12, 4}, {16, 16}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {-5, 2, 0}, {-3, -2, -2}, {4, 12, 4}, {40, 16}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {5, 2, 0}, {-1, -2, -2}, {4, 12, 4}, {40, 16}, MA_NONE, 0, 0, 0.0f, {0}, 1 },
	{ {-1.9f, 12.0f, 0.0f}, {-2, 0, -2}, {4, 12, 4}, {0, 16}, MA_NONE, 0, 0, 0.0f, {0} },
	{ {1.9f, 12.0f, 0.0f}, {-2, 0, -2}, {4, 12, 4}, {0, 16}, MA_NONE, 0, 0, 0.0f, {0}, 1 },
};

static int player_load_textures(void)
{
	if (!sd_asset_open_tpl(&armor_tpl, "armor.tpl", NULL)) return 0;
	if (TPL_GetTexture(&armor_tpl, 0, &armor_tex) < 0) return 0;
	GX_InitTexObjFilterMode(&armor_tex, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&armor_tex, GX_CLAMP, GX_CLAMP);
	return 1;
}

/* ModelBiped.setRotationAngles */
static void player_pose(const PlayerPose *p, MobPart *parts)
{
	f32 phase = p->walk * 0.6662f, amt = p->walk_amount, sway_z = cosf(p->age * 0.09f) * 0.05f + 0.05f, sway_x = sinf(p->age * 0.067f) * 0.05f;
	MobPart *ra = &parts[PL_RIGHT_ARM], *la = &parts[PL_LEFT_ARM], *rl = &parts[PL_RIGHT_LEG], *ll = &parts[PL_LEFT_LEG];
	memcpy(parts, player_parts, sizeof player_parts);
	parts[PL_HEAD].rot[0] = -p->head_pitch;
	parts[PL_HEAD].rot[1] = p->head_turn;
	ra->rot[0] = cosf(phase + MOB_PI) * 2.0f * amt * 0.5f;
	la->rot[0] = cosf(phase) * 2.0f * amt * 0.5f;
	rl->rot[0] = cosf(phase) * 1.4f * amt;
	ll->rot[0] = cosf(phase + MOB_PI) * 1.4f * amt;
	if (p->riding) {
		ra->rot[0] -= MOB_PI / 5.0f;
		la->rot[0] -= MOB_PI / 5.0f;
		rl->rot[0] = ll->rot[0] = -MOB_PI * 2.0f / 5.0f;
		rl->rot[1] = MOB_PI / 10.0f;
		ll->rot[1] = -MOB_PI / 10.0f;
	}
	if (p->held) ra->rot[0] = ra->rot[0] * 0.5f - MOB_PI / 10.0f * (p->blocking ? 3.0f : 1.0f);
	if (p->blocking) ra->rot[1] = -0.5235988f;
	if (p->swing > 0.0f) {
		f32 s = p->swing, f = 1.0f - s, turn = sinf(sqrtf(s) * MOB_PI * 2.0f) * 0.2f, down, up;
		parts[PL_BODY].rot[1] = turn;
		ra->pivot[2] = sinf(turn) * 5.0f;
		ra->pivot[0] = -cosf(turn) * 5.0f;
		la->pivot[2] = -sinf(turn) * 5.0f;
		la->pivot[0] = cosf(turn) * 5.0f;
		ra->rot[1] += turn;
		la->rot[1] += turn;
		la->rot[0] += turn;
		f *= f;
		f *= f;
		down = sinf((1.0f - f) * MOB_PI);
		up = sinf(s * MOB_PI) * -(parts[PL_HEAD].rot[0] - 0.7f) * 0.75f;
		ra->rot[0] -= down * 1.2f + up;
		ra->rot[1] += turn * 2.0f;
		ra->rot[2] = sinf(s * MOB_PI) * -0.4f;
	}
	if (p->sneaking) {
		parts[PL_BODY].rot[0] = 0.5f;
		ra->rot[0] += 0.4f;
		la->rot[0] += 0.4f;
		rl->pivot[2] = ll->pivot[2] = 4.0f;
		rl->pivot[1] = ll->pivot[1] = 9.0f;
		parts[PL_HEAD].pivot[1] = 1.0f;
	}
	ra->rot[2] += sway_z;
	la->rot[2] -= sway_z;
	ra->rot[0] += sway_x;
	la->rot[0] -= sway_x;
	if (p->aiming) {
		ra->rot[0] = la->rot[0] = -MOB_HALF_PI + parts[PL_HEAD].rot[0] + sway_x;
		ra->rot[1] = -0.1f + parts[PL_HEAD].rot[1];
		la->rot[1] = 0.5f + parts[PL_HEAD].rot[1];
		ra->rot[2] = sway_z;
		la->rot[2] = -sway_z;
	}
	parts[PL_HAT] = parts[PL_HEAD];
	memcpy(parts[PL_HAT].uv, player_parts[PL_HAT].uv, sizeof parts[PL_HAT].uv);
	parts[PL_HAT].grow = 0.5f;
}

/* RenderPlayer.renderEquippedItems: the arm, the hand offset, then the pose of the kind of thing held. */
static void draw_player_held(const PlayerPose *p, const Mob *m, const MobModel *model, const MobPart *arm, GXColor light)
{
	HeldCtx h;
	FlatItem src;
	int block = is_block_item(p->held) && entity_item_is_cube(p->held);
	int tool = !block && (item_def(p->held)->durability && !item_def(p->held)->armor_slot);
	h.mob = m;
	h.model = model;
	h.ms = sinf(m->body_yaw);
	h.mc = cosf(m->body_yaw);
	xf_identity(&h.xf);
	xf_translate(&h.xf, arm->pivot[0] * MOB_UNIT, arm->pivot[1] * MOB_UNIT, arm->pivot[2] * MOB_UNIT);
	xf_rotate(&h.xf, 2, arm->rot[2]);
	xf_rotate(&h.xf, 1, arm->rot[1]);
	xf_rotate(&h.xf, 0, arm->rot[0]);
	xf_translate(&h.xf, -0.0625f, 0.4375f, 0.0625f);
	if (block) {
		static const f32 middle[3] = { 0.0f, 0.0f, 0.0f };
		f32 at[3];
		xf_translate(&h.xf, 0.0f, 0.1875f, -0.3125f);
		held_point(&h, middle, at);
		draw_cargo_block(p->held, at[0], at[1], at[2], 0.35f, m->body_yaw + 0.785f, portrait ? 2 : 0);
		return;
	}
	if (tool) {
		xf_translate(&h.xf, 0.0f, 0.1875f, 0.0f);
		xf_scale(&h.xf, 0.625f, -0.625f, 0.625f);
		xf_rotate(&h.xf, 0, -100.0f * MOB_PI / 180.0f);
		xf_rotate(&h.xf, 1, 45.0f * MOB_PI / 180.0f);
	} else {
		xf_translate(&h.xf, 0.25f, 0.1875f, -0.1875f);
		xf_scale(&h.xf, 0.375f, 0.375f, 0.375f);
		xf_rotate(&h.xf, 2, 60.0f * MOB_PI / 180.0f);
		xf_rotate(&h.xf, 0, -90.0f * MOB_PI / 180.0f);
		xf_rotate(&h.xf, 2, 20.0f * MOB_PI / 180.0f);
	}
	xf_scale(&h.xf, 1.5f, 1.5f, 1.5f);
	xf_rotate(&h.xf, 1, 50.0f * MOB_PI / 180.0f);
	xf_rotate(&h.xf, 2, 335.0f * MOB_PI / 180.0f);
	xf_translate(&h.xf, -0.9375f, -0.0625f, 0.0f);
	flat_item_source(&src, p->held, light);
	flat_item_stack(&src, p->held, p->held_wear, p->held_tag, p->held_ench, GX_VTXFMT6, held_point, &h, 0);
}

/* The parts of a list picked by bit, in one batch from the texture bound. */
static void player_batch(const Mob *m, const MobModel *model, const MobPart *parts, unsigned mask, const GXColor colours[6])
{
	int i, boxes = 0;
	for (i = 0; i < PL_PARTS; ++i) boxes += (int)((mask >> i) & 1u);
	if (!boxes) return;
	GX_Begin(GX_QUADS, GX_VTXFMT6, boxes * 24);
	for (i = 0; i < PL_PARTS; ++i)
		if (mask & (1u << i)) emit_part(m, model, &parts[i], 0.9375f, sinf(m->body_yaw), cosf(m->body_yaw), colours);
	GX_End();
}

/* What a zombie or skeleton wears and holds, cut from the player's armour sheet and posed by its own limbs. */
static void draw_mob_armour(const Mob *m, f32 scale, f32 ms, f32 mc, const GXColor colours[6])
{
	/* head, body, right and left arm, right and left leg, as zombie_parts lists them */
	static const struct { u8 mask; f32 grow; u8 layer; } pieces[4] = { { 1, 1.0f, 0 }, { 2 | 4 | 8, 1.0f, 0 }, { 2 | 16 | 32, 0.5f, 1 }, { 16 | 32, 1.0f, 0 } };
	const MobPart *posed = m->kind == MOB_SKELETON ? skeleton_parts : zombie_parts;
	MobPart parts[6];
	MobModel worn = { parts, 6, 0, 0, 448, 24, 0 };
	int i, k;
	if (m->kind != MOB_ZOMBIE && m->kind != MOB_SKELETON && m->kind != MOB_PIGZOMBIE) return;
	for (i = 0; i < 4; ++i) {
		int boxes = 0;
		if (!m->gear[i]) continue;
		for (k = 0; k < 6; ++k) {
			parts[k] = zombie_parts[k];
			parts[k].anim = posed[k].anim;
			parts[k].phase = posed[k].phase;
			parts[k].grow = pieces[i].grow;
			parts[k].uv[1] = (s16)(parts[k].uv[1] + ((m->gear[i] - 1) * 2 + pieces[i].layer) * 32);
			boxes += (pieces[i].mask >> k) & 1;
		}
		GX_LoadTexObj(&armor_tex, GX_TEXMAP0);
		GX_Begin(GX_QUADS, GX_VTXFMT6, boxes * 24);
		for (k = 0; k < 6; ++k)
			if (pieces[i].mask & (1u << k)) emit_part(m, &worn, &parts[k], scale, ms, mc, colours);
		GX_End();
		if (ench_count(&m->found[i])) {
			/* RendererLivingEntity's glint: two purple sweeps of the shimmer over the piece, turned a third apart */
			GXColor purple[6];
			int f, pass;
			for (f = 0; f < 6; ++f) purple[f] = (GXColor){ 97, 48, 155, 255 };
			GX_LoadTexObj(&glint_texture, GX_TEXMAP0);
			GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
			GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCCLR, GX_BL_ONE, GX_LO_CLEAR);
			GX_SetZMode(GX_TRUE, GX_EQUAL, GX_FALSE);
			GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
			for (pass = 0; pass < 2; ++pass) {
				f32 turn = (30.0f - (f32)pass * 60.0f) * MOB_PI / 180.0f, c = cosf(turn) / 3.0f, s = sinf(turn) / 3.0f;
				f32 along = fmodf(m->age * (0.001f + (f32)pass * 0.003f) * 20.0f, 3.0f);
				Mtx slide;
				guMtxIdentity(slide);
				slide[0][0] = c; slide[0][1] = -s * 14.0f; slide[0][3] = -s * along; /* the armour sheet is fourteen layers tall */
				slide[1][0] = s; slide[1][1] = c * 14.0f; slide[1][3] = c * along;
				GX_LoadTexMtxImm(slide, GX_TEXMTX0, GX_MTX2x4);
				GX_Begin(GX_QUADS, GX_VTXFMT6, boxes * 24);
				for (k = 0; k < 6; ++k)
					if (pieces[i].mask & (1u << k)) emit_part(m, &worn, &parts[k], scale, ms, mc, purple);
				GX_End();
			}
			GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
			setup_mob_pipeline();
		}
	}
	if (!m->gear[0] && (m->found[0].item == BLOCK_PUMPKIN || m->found[0].item == BLOCK_JACK_O_LANTERN)) {
		/* RenderBiped: the block on the head at five eighths */
		static const MobPart hat = { {0, 0, 0}, {-8, -14.4f, -8}, {16, 16, 16}, {0, 0}, MA_HEAD, 0, 0, 0.0f, {0}, 0, 0, 0.625f };
		static const MobModel wearing = { &hat, 1, 0, 0, 64, 24, 0 };
		GX_LoadTexObj(&mob_tex[m->found[0].item == BLOCK_PUMPKIN ? MOBTEX_PUMPKIN : MOBTEX_JACK], GX_TEXMAP0);
		GX_Begin(GX_QUADS, GX_VTXFMT6, 24);
		emit_part(m, &wearing, &hat, scale, ms, mc, colours);
		GX_End();
	}
}

/* RenderBiped.renderEquippedItems: the weapon in a zombie's or skeleton's right hand. */
/* RenderWitch.renderEquippedItems: the bottle it drinks from, hung off the nose. */
static void draw_witch_potion(const Mob *m)
{
	const MobModel *model = &mob_models[m->kind];
	HeldCtx h;
	FlatItem src;
	h.mob = m;
	h.model = model;
	h.ms = sinf(m->body_yaw);
	h.mc = cosf(m->body_yaw);
	xf_identity(&h.xf);
	xf_translate(&h.xf, 0.0f, -2.0f * MOB_UNIT, 0.0f);
	xf_rotate(&h.xf, 2, cosf(m->age * 0.01f * (f32)((m - mobs) % 10)) * 2.5f * MOB_PI / 180.0f);
	xf_rotate(&h.xf, 0, -0.9f);
	xf_translate(&h.xf, -0.0625f, 0.53125f, 0.21875f);
	xf_translate(&h.xf, 0.25f, 0.1875f, -0.1875f);
	xf_scale(&h.xf, 0.375f, 0.375f, 0.375f);
	xf_rotate(&h.xf, 2, 60.0f * MOB_PI / 180.0f);
	xf_rotate(&h.xf, 0, -90.0f * MOB_PI / 180.0f);
	xf_rotate(&h.xf, 2, 20.0f * MOB_PI / 180.0f);
	xf_rotate(&h.xf, 0, -15.0f * MOB_PI / 180.0f);
	xf_rotate(&h.xf, 2, 40.0f * MOB_PI / 180.0f);
	xf_scale(&h.xf, 1.5f, 1.5f, 1.5f);
	xf_rotate(&h.xf, 1, 50.0f * MOB_PI / 180.0f);
	xf_rotate(&h.xf, 2, 335.0f * MOB_PI / 180.0f);
	xf_translate(&h.xf, -0.9375f, -0.0625f, 0.0f);
	mob_scale_y = 1.0f;
	mob_tilt(m);
	flat_item_source(&src, ITEM_POTION, light_color_at(floor_to_int(m->x), floor_to_int(m->y + 0.5f), floor_to_int(m->z)));
	flat_item_stack(&src, ITEM_POTION, m->drink, 0, NULL, GX_VTXFMT6, held_point, &h, 0);
}

static void draw_mob_weapon(const Mob *m)
{
	const MobModel *model = &mob_models[m->kind];
	const MobPart *posed = &model->parts[2];
	MobPart arm = *posed;
	PlayerPose pose;
	GXColor light = light_color_at(floor_to_int(m->x), floor_to_int(m->y + 0.5f), floor_to_int(m->z));
	f32 rot[3], pivot[3];
	int k;
	part_pose(posed, m, rot);
	part_pivot(posed, m, pivot);
	for (k = 0; k < 3; ++k) { arm.rot[k] = rot[k]; arm.pivot[k] = pivot[k]; }
	memset(&pose, 0, sizeof pose);
	pose.held = m->wield;
	if (m->found[4].item == m->wield) {
		pose.held_wear = m->found[4].wear;
		pose.held_ench = m->found[4].ench;
	}
	mob_scale_y = 1.0f;
	mob_tilt(m);
	draw_player_held(&pose, m, model, &arm, light);
}

void draw_player_model(const PlayerPose *p)
{
	/* what each worn piece covers, how far it stands off the skin, and which of its two layers it is cut from */
	static const struct { unsigned mask; f32 grow; u8 layer; } pieces[4] = {
		{ 1u << PL_HEAD, 1.0f, 0 },
		{ 1u << PL_BODY | 1u << PL_RIGHT_ARM | 1u << PL_LEFT_ARM, 1.0f, 0 },
		{ 1u << PL_BODY | 1u << PL_RIGHT_LEG | 1u << PL_LEFT_LEG, 0.5f, 1 },
		{ 1u << PL_RIGHT_LEG | 1u << PL_LEFT_LEG, 1.0f, 0 }
	};
	static const MobModel body = { player_parts, PL_PARTS, 0, 0, 32, 24, 0 }, worn = { player_parts, PL_PARTS, 0, 0, 448, 24, 0 };
	GXColor light = portrait ? (GXColor){ 255, 255, 255, 255 } : light_color_at(floor_to_int(p->x), floor_to_int(p->y + 0.5f), floor_to_int(p->z)), colours[6];
	MobPart parts[PL_PARTS], armour[PL_PARTS];
	Mob m;
	int f, i, k;
	memset(&m, 0, sizeof m);
	m.kind = MOB_ZOMBIE;
	m.x = p->x;
	m.y = p->sneaking ? p->y - 0.125f : p->y;
	m.z = p->z;
	m.body_yaw = p->body_yaw;
	mob_scale_y = 0.9375f;
	mob_offset_y = 0.0f;
	mob_roll = 0.0f;
	for (f = 0; f < 6; ++f) colours[f] = shade_colour(light, face_shades[face_shade[f]], 0xFFFFFF);
	player_pose(p, parts);
	setup_mob_pipeline();
	if (!p->invisible) {
		GX_LoadTexObj(&skin_texture, GX_TEXMAP0);
		player_batch(&m, &body, parts, (1u << PL_PARTS) - 1u, colours);
	}
	for (i = 0; i < 4; ++i) {
		if (p->armour[i] < 0) continue;
		memcpy(armour, parts, sizeof armour);
		for (k = 0; k < PL_PARTS; ++k) {
			armour[k].grow = pieces[i].grow;
			armour[k].uv[1] = (s16)(armour[k].uv[1] + (p->armour[i] * 2 + pieces[i].layer) * 32);
		}
		GX_LoadTexObj(&armor_tex, GX_TEXMAP0);
		if (p->dye[i] && p->armour[i] == 0) {
			/* RenderBiped: the bare leather in the dye's colour, then the overlay in its own */
			GXColor dyed[6];
			for (f = 0; f < 6; ++f)
				dyed[f] = (GXColor){ (u8)(colours[f].r * ((p->dye[i] >> 16) & 255) / 255), (u8)(colours[f].g * ((p->dye[i] >> 8) & 255) / 255), (u8)(colours[f].b * (p->dye[i] & 255) / 255), colours[f].a };
			for (k = 0; k < PL_PARTS; ++k) armour[k].uv[1] = (s16)(armour[k].uv[1] + 10 * 32);
			player_batch(&m, &worn, armour, pieces[i].mask, dyed);
			for (k = 0; k < PL_PARTS; ++k) armour[k].uv[1] = (s16)(armour[k].uv[1] + 2 * 32);
		}
		player_batch(&m, &worn, armour, pieces[i].mask, colours);
	}
	if (p->head_block) {
		static const f32 centre[3] = { 0.0f, -4.0f, 0.0f };
		f32 at[3];
		mob_point(&m, &body, 0.9375f, sinf(m.body_yaw), cosf(m.body_yaw), centre, at);
		draw_cargo_block(p->head_block, at[0], at[1] + 0.25f, at[2], 1.15f, p->body_yaw - p->head_turn, portrait ? 2 : 0);
		setup_mob_pipeline();
	}
	if (p->held) draw_player_held(p, &m, &body, &parts[PL_RIGHT_ARM], light);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_TRUE);
}

void draw_player_model_flat(const PlayerPose *p, f32 x, f32 y, f32 z, f32 unit_x, f32 unit_y, f32 tilt)
{
	Mtx view, scale, lean;
	guMtxScale(scale, unit_x, unit_y, unit_x * 0.05f);
	guMtxRotDeg(lean, 'x', tilt);
	guMtxConcat(scale, lean, view);
	guMtxTransApply(view, view, x, y, z);
	GX_SetFog(GX_FOG_NONE, 0.0f, 0.0f, PROJECTION_NEAR, PROJECTION_FAR, frame_sky_color);
	GX_LoadPosMtxImm(view, GX_PNMTX0);
	portrait = 1;
	draw_player_model(p);
	portrait = 0;
}
