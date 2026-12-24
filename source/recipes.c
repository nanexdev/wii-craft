#include "relics.h"
#include "recipes.h"
#include "blocks.h"
#include "items.h"
#include "mobs.h"
#include "stack_data.h"
#include <string.h>
#include <stdlib.h>

typedef struct {
	const char *name;
	u16 id;
} NameId;

/* Every block and item by its enumerator name, so recipes can be written as text. Items come first: where a block shares a name (WHEAT, NETHER_BRICK), "@NAME" asks for the block. */
static const NameId names[] = {
#define ITEM_ENTRY(id, def) { #id, ITEM_##id },
#include "item_list.h"
#undef ITEM_ENTRY
#define BLOCK_ENTRY(id, def) { "@" #id, BLOCK_##id },
#include "block_list.h"
#include "block2_list.h"
#undef BLOCK_ENTRY
};

enum { G_PLANKS = 0xFF01, G_LOGS, G_COAL, G_WOOL, G_SAND, G_SANDSTONE, G_STONEBRICK, G_QUARTZ, G_WOODSLAB };

static const u16 plank_blocks[6] = { BLOCK_OAK_PLANKS, BLOCK_SPRUCE_PLANKS, BLOCK_BIRCH_PLANKS, BLOCK_JUNGLE_PLANKS, BLOCK_ACACIA_PLANKS, BLOCK_DARK_OAK_PLANKS };
static const u16 log_blocks[6] = { BLOCK_LOG, BLOCK_SPRUCE_LOG, BLOCK_BIRCH_LOG, BLOCK_JUNGLE_LOG, BLOCK_ACACIA_LOG, BLOCK_DARK_OAK_LOG };

static int name_id(const char *s, int len)
{
	size_t i;
	char buf[40];
	if (len <= 0 || len >= (int)sizeof buf) return -1;
	memcpy(buf, s, (size_t)len);
	buf[len] = 0;
	if (buf[0] == '#') {
		if (!strcmp(buf, "#PLANKS")) return G_PLANKS;
		if (!strcmp(buf, "#LOGS")) return G_LOGS;
		if (!strcmp(buf, "#COAL")) return G_COAL;
		if (!strcmp(buf, "#WOOL")) return G_WOOL;
		if (!strcmp(buf, "#SAND")) return G_SAND;
		if (!strcmp(buf, "#SANDSTONE")) return G_SANDSTONE;
		if (!strcmp(buf, "#STONEBRICK")) return G_STONEBRICK;
		if (!strcmp(buf, "#QUARTZ")) return G_QUARTZ;
		if (!strcmp(buf, "#WOODSLAB")) return G_WOODSLAB;
		return -1;
	}
	for (i = 0; i < sizeof names / sizeof names[0]; ++i) {
		const char *n = names[i].name;
		if (!strcmp(n, buf)) return names[i].id;
	}
	return -1;
}

static int ing_match(int ing, int item)
{
	int i;
	if (ing < 0xFF00) return ing == item;
	switch (ing) {
	case G_PLANKS: for (i = 0; i < 6; ++i) if (plank_blocks[i] == item) return 1; return 0;
	case G_LOGS: for (i = 0; i < 6; ++i) if (log_blocks[i] == item) return 1; return 0;
	case G_COAL: return item == ITEM_COAL || item == ITEM_CHARCOAL;
	case G_WOOL: return item >= BLOCK_WHITE_WOOL && item <= BLOCK_BLACK_WOOL;
	/* where the game asks for a block of any kind */
	case G_SAND: return item == BLOCK_SAND || item == BLOCK_RED_SAND;
	case G_SANDSTONE: return item == BLOCK_SANDSTONE || item == BLOCK_CARVED_SANDSTONE || item == BLOCK_SMOOTH_SANDSTONE;
	case G_STONEBRICK: return item == BLOCK_STONEBRICK || item == BLOCK_MOSSY_STONEBRICK || item == BLOCK_CRACKED_STONEBRICK || item == BLOCK_CARVED_STONEBRICK;
	case G_QUARTZ: return item == BLOCK_QUARTZ_BLOCK || item == BLOCK_CHISELED_QUARTZ || item == BLOCK_QUARTZ_PILLAR;
	case G_WOODSLAB: return item >= BLOCK_OAK_SLAB && item <= BLOCK_DARK_OAK_SLAB_TOP;
	}
	return 0;
}

typedef struct {
	u16 out;
	u8 count, w, h, shapeless, n;
	u16 ing[9];
} Recipe;

#define RECIPE_MAX 600
static Recipe recipes[RECIPE_MAX];
static int recipe_count;

#define TOOLSET(PFX, MAT) \
	"S|" PFX "_PICKAXE|1|MMM/ S / S|M=" MAT ",S=STICK", \
	"S|" PFX "_AXE|1|MM/MS/ S|M=" MAT ",S=STICK", \
	"S|" PFX "_SHOVEL|1|M/S/S|M=" MAT ",S=STICK", \
	"S|" PFX "_HOE|1|MM/ S/ S|M=" MAT ",S=STICK", \
	"S|" PFX "_SWORD|1|M/M/S|M=" MAT ",S=STICK"
#define ARMORSET(PFX, MAT) \
	"S|" PFX "_HELMET|1|MMM/M M|M=" MAT, \
	"S|" PFX "_CHESTPLATE|1|M M/MMM/MMM|M=" MAT, \
	"S|" PFX "_LEGGINGS|1|MMM/M M/M M|M=" MAT, \
	"S|" PFX "_BOOTS|1|M M/M M|M=" MAT
#define PLANKS_FROM(LOG, PL) "N|@" PL "|4|@" LOG
#define STORE(BLOCKNAME, ITEMNAME) "S|@" BLOCKNAME "|1|III/III/III|I=" ITEMNAME, "N|" ITEMNAME "|9|@" BLOCKNAME
#define SLAB(SLABNAME, MAT) "S|@" SLABNAME "|6|MMM|M=" MAT
#define STAIRS(STAIRNAME, MAT) "S|@" STAIRNAME "|4|M  /MM /MMM|M=" MAT

#define STAINED(C) "S|@" #C "_CLAY|8|TTT/TDT/TTT|T=@TERRACOTTA,D=DYE_" #C

/* S: shaped as pattern|keys, N: shapeless. Shaped recipes also match their mirror image. */
static const char *const recipe_text[] = {
	"S|STICK|4|P/P|P=#PLANKS",
	"S|@CRAFTING_TABLE|1|PP/PP|P=#PLANKS",
	"S|@FURNACE|1|CCC/C C/CCC|C=@COBBLESTONE",
	"S|@CHEST|1|PPP/P P/PPP|P=#PLANKS",
	"S|BED|1|WWW/PPP|W=#WOOL,P=#PLANKS",
	"S|@TORCH|4|C/S|C=#COAL,S=STICK",
	"S|@LADDER|3|S S/SSS/S S|S=STICK",
	"S|@OAK_FENCE|2|SSS/SSS|S=STICK",
	"S|@GLASS_PANE|16|GGG/GGG|G=@GLASS",
	"S|@TRAPDOOR|2|PPP/PPP|P=#PLANKS",
	"S|@FENCE_GATE|1|SPS/SPS|S=STICK,P=#PLANKS",
	"S|@STONE_BUTTON|1|S|S=@STONE",
	"S|@ENCHANTING_TABLE|1| B /DOD/OOO|B=BOOK,D=DIAMOND,O=@OBSIDIAN",
	"S|@BREWING_STAND|1| R /CCC|R=BLAZE_ROD,C=@COBBLESTONE",
	"S|GLASS_BOTTLE|3|G G/ G |G=@GLASS",
	"S|WOODEN_DOOR|1|PP/PP/PP|P=#PLANKS",
	"S|IRON_DOOR|1|II/II/II|I=IRON_INGOT",
	"S|SIGN|3|PPP/PPP/ S |P=#PLANKS,S=STICK",
	"S|BOWL|4|P P/ P |P=#PLANKS",
	"S|BUCKET|1|I I/ I |I=IRON_INGOT",
	"S|SHEARS|1| I/I |I=IRON_INGOT",
	"N|FLINT_AND_STEEL|1|IRON_INGOT,FLINT",
	"S|BOW|1| ST/S T/ ST|S=STICK,T=STRING",
	"S|ARROW|4|F/S/W|F=FLINT,S=STICK,W=FEATHER",
	"S|FISHING_ROD|1|  S/ ST/S T|S=STICK,T=STRING",
	"S|CARROT_ON_A_STICK|1|R / C|R=FISHING_ROD,C=CARROT",
	"S|BOAT|1|P P/PPP|P=#PLANKS",
	"S|BREAD|1|WWW|W=WHEAT",
	"S|COOKIE|8|WDW|W=WHEAT,D=DYE_BROWN",
	"N|PUMPKIN_PIE|1|@PUMPKIN,SUGAR,EGG",
	"N|MUSHROOM_STEW|1|@RED_MUSHROOM,@BROWN_MUSHROOM,BOWL",
	"S|GOLDEN_APPLE|1|GGG/GAG/GGG|G=GOLD_INGOT,A=APPLE",
	"S|ENCHANTED_GOLDEN_APPLE|1|GGG/GAG/GGG|G=@GOLD_BLOCK,A=APPLE",
	"S|GOLDEN_CARROT|1|GGG/GCG/GGG|G=GOLD_NUGGET,C=CARROT",
	"S|GLISTERING_MELON|1|GGG/GMG/GGG|G=GOLD_NUGGET,M=MELON_SLICE",
	"N|GOLD_NUGGET|9|GOLD_INGOT",
	"S|GOLD_INGOT|1|NNN/NNN/NNN|N=GOLD_NUGGET",
	STORE("IRON_BLOCK", "IRON_INGOT"),
	STORE("GOLD_BLOCK", "GOLD_INGOT"),
	STORE("DIAMOND_BLOCK", "DIAMOND"),
	STORE("EMERALD_BLOCK", "EMERALD"),
	STORE("LAPIS_BLOCK", "DYE_BLUE"),
	STORE("REDSTONE_BLOCK", "REDSTONE"),
	STORE("COAL_BLOCK", "COAL"),
	STORE("HAY_BLOCK", "WHEAT"),
	"S|@SANDSTONE|1|SS/SS|S=@SAND",
	"S|@QUARTZ_BLOCK|1|QQ/QQ|Q=QUARTZ",
	"S|@CHISELED_QUARTZ|1|S/S|S=@QUARTZ_SLAB",
	"S|@QUARTZ_PILLAR|2|Q/Q|Q=@QUARTZ_BLOCK",
	"S|@BRICKS|1|BB/BB|B=BRICK",
	"S|@STONEBRICK|4|SS/SS|S=@STONE",
	"S|@NETHER_BRICK|1|BB/BB|B=NETHER_BRICK",
	"S|@CLAY|1|CC/CC|C=CLAY_BALL",
	"S|@SNOW|1|SS/SS|S=SNOWBALL",
	"S|@GLOWSTONE|1|GG/GG|G=GLOWSTONE_DUST",
	"S|@TNT|1|GSG/SGS/GSG|G=GUNPOWDER,S=#SAND",
	"S|@BOOKSHELF|1|PPP/BBB/PPP|P=#PLANKS,B=BOOK",
	"N|BOOK|1|PAPER,PAPER,PAPER,LEATHER",
	"S|PAPER|3|SSS|S=@SUGAR_CANE",
	"N|SUGAR|1|@SUGAR_CANE",
	"S|@JUKEBOX|1|PPP/PDP/PPP|P=#PLANKS,D=DIAMOND",
	"S|@NOTEBLOCK|1|PPP/PRP/PPP|P=#PLANKS,R=REDSTONE",
	"S|@REDSTONE_LAMP_OFF|1| R /RGR/ R |R=REDSTONE,G=@GLOWSTONE",
	"S|COMPASS|1| I /IRI/ I |I=IRON_INGOT,R=REDSTONE",
	"S|CLOCK|1| G /GRG/ G |G=GOLD_INGOT,R=REDSTONE",
	"S|MINECART|1|I I/III|I=IRON_INGOT",
	"S|FRAME|1|SSS/SLS/SSS|S=STICK,L=LEATHER",
	"S|PAINTING|1|SSS/SWS/SSS|S=STICK,W=#WOOL",
	"N|WRITABLE_BOOK|1|BOOK,DYE_BLACK,FEATHER",
	"N|BLAZE_POWDER|2|BLAZE_ROD",
	"N|FIRE_CHARGE|3|BLAZE_POWDER,#COAL,GUNPOWDER",
	"N|ENDER_EYE|1|ENDER_PEARL,BLAZE_POWDER",
	"S|@MELON|1|MMM/MMM/MMM|M=MELON_SLICE",
	"S|MELON_SEEDS|1|M|M=MELON_SLICE",
	"S|PUMPKIN_SEEDS|4|P|P=@PUMPKIN",
	"S|@ANVIL|1|BBB/ I /III|B=@IRON_BLOCK,I=IRON_INGOT",
	"S|LEAD|2|SS /SB /  S|S=STRING,B=SLIMEBALL",
	"S|EMPTY_MAP|1|PPP/PCP/PPP|P=PAPER,C=COMPASS",
	"S|@WHITE_WOOL|1|SS/SS|S=STRING",
	"S|@SNOW_LAYER|6|SSS|S=@SNOW",
	"S|@SMOOTH_SANDSTONE|4|SS/SS|S=#SANDSTONE",
	"S|@CARVED_SANDSTONE|1|S/S|S=@SANDSTONE_SLAB",
	"S|CHEST_MINECART|1|C/M|C=@CHEST,M=MINECART",
	"S|FURNACE_MINECART|1|F/M|F=@FURNACE,M=MINECART",
	"S|TNT_MINECART|1|T/M|T=@TNT,M=MINECART",
	"N|FERMENTED_SPIDER_EYE|1|SPIDER_EYE,@BROWN_MUSHROOM,SUGAR",
	"N|MAGMA_CREAM|1|BLAZE_POWDER,SLIMEBALL",
	"N|DYE_MAGENTA|3|DYE_BLUE,DYE_RED,DYE_PINK",
	"N|DYE_MAGENTA|4|DYE_BLUE,DYE_RED,DYE_RED,DYE_WHITE",
	"N|DYE_SILVER|3|DYE_BLACK,DYE_WHITE,DYE_WHITE",
	"N|DYE_LIGHT_BLUE|1|@BLUE_ORCHID",
	"N|DYE_MAGENTA|1|@ALLIUM",
	"N|DYE_SILVER|1|@HOUSTONIA",
	"N|DYE_RED|1|@RED_TULIP",
	"N|DYE_ORANGE|1|@ORANGE_TULIP",
	"N|DYE_SILVER|1|@WHITE_TULIP",
	"N|DYE_PINK|1|@PINK_TULIP",
	"N|DYE_SILVER|1|@OXEYE_DAISY",
	STAINED(WHITE), STAINED(ORANGE), STAINED(MAGENTA), STAINED(LIGHT_BLUE), STAINED(YELLOW), STAINED(LIME), STAINED(PINK), STAINED(GRAY), STAINED(SILVER), STAINED(CYAN), STAINED(PURPLE), STAINED(BLUE), STAINED(BROWN), STAINED(GREEN), STAINED(RED), STAINED(BLACK),
	"N|DYE_WHITE|3|BONE",
	"N|DYE_RED|1|@ROSE",
	"N|DYE_YELLOW|1|@DANDELION",
	"N|DYE_PINK|2|DYE_RED,DYE_WHITE",
	"N|DYE_ORANGE|2|DYE_RED,DYE_YELLOW",
	"N|DYE_LIME|2|DYE_GREEN,DYE_WHITE",
	"N|DYE_LIGHT_BLUE|2|DYE_BLUE,DYE_WHITE",
	"N|DYE_CYAN|2|DYE_BLUE,DYE_GREEN",
	"N|DYE_PURPLE|2|DYE_BLUE,DYE_RED",
	"N|DYE_GRAY|2|DYE_BLACK,DYE_WHITE",
	"N|DYE_SILVER|2|DYE_GRAY,DYE_WHITE",
	"N|DYE_MAGENTA|2|DYE_PURPLE,DYE_PINK",
	PLANKS_FROM("LOG", "OAK_PLANKS"), PLANKS_FROM("SPRUCE_LOG", "SPRUCE_PLANKS"), PLANKS_FROM("BIRCH_LOG", "BIRCH_PLANKS"),
	PLANKS_FROM("JUNGLE_LOG", "JUNGLE_PLANKS"), PLANKS_FROM("ACACIA_LOG", "ACACIA_PLANKS"), PLANKS_FROM("DARK_OAK_LOG", "DARK_OAK_PLANKS"),
	SLAB("STONE_SLAB", "@STONE"), SLAB("COBBLE_SLAB", "@COBBLESTONE"), SLAB("SANDSTONE_SLAB", "#SANDSTONE"), SLAB("BRICK_SLAB", "@BRICKS"),
	SLAB("OAK_SLAB", "@OAK_PLANKS"), SLAB("SPRUCE_SLAB", "@SPRUCE_PLANKS"), SLAB("BIRCH_SLAB", "@BIRCH_PLANKS"),
	SLAB("JUNGLE_SLAB", "@JUNGLE_PLANKS"), SLAB("ACACIA_SLAB", "@ACACIA_PLANKS"), SLAB("DARK_OAK_SLAB", "@DARK_OAK_PLANKS"),
	STAIRS("OAK_STAIRS", "@OAK_PLANKS"), STAIRS("COBBLE_STAIRS", "@COBBLESTONE"), STAIRS("SANDSTONE_STAIRS", "#SANDSTONE"), STAIRS("BRICK_STAIRS", "@BRICKS"),
	TOOLSET("WOODEN", "#PLANKS"), TOOLSET("STONE", "@COBBLESTONE"), TOOLSET("IRON", "IRON_INGOT"), TOOLSET("GOLD", "GOLD_INGOT"), TOOLSET("DIAMOND", "DIAMOND"),
	ARMORSET("LEATHER", "LEATHER"), ARMORSET("IRON", "IRON_INGOT"), ARMORSET("GOLD", "GOLD_INGOT"), ARMORSET("DIAMOND", "DIAMOND"),
	ARMORSET("CHAINMAIL", "@FIRE"), /* as in the game: out of fire itself, which only a creative player can hold */
	/* later blocks */
	STAIRS("SPRUCE_STAIRS", "@SPRUCE_PLANKS"),
	STAIRS("BIRCH_STAIRS", "@BIRCH_PLANKS"),
	STAIRS("JUNGLE_STAIRS", "@JUNGLE_PLANKS"),
	STAIRS("ACACIA_STAIRS", "@ACACIA_PLANKS"),
	STAIRS("DARK_OAK_STAIRS", "@DARK_OAK_PLANKS"),
	STAIRS("STONE_BRICK_STAIRS", "#STONEBRICK"),
	STAIRS("NETHER_BRICK_STAIRS", "@NETHER_BRICK"),
	STAIRS("QUARTZ_STAIRS", "#QUARTZ"),
	SLAB("STONE_BRICK_SLAB", "#STONEBRICK"), SLAB("NETHER_BRICK_SLAB", "@NETHER_BRICK"), SLAB("QUARTZ_SLAB", "#QUARTZ"),
	"S|@NETHER_BRICK_FENCE|6|MMM/MMM|M=@NETHER_BRICK",
	"S|@COBBLE_WALL|6|MMM/MMM|M=@COBBLESTONE", "S|@MOSSY_COBBLE_WALL|6|MMM/MMM|M=@MOSSY_COBBLESTONE",
	"S|@IRON_BARS|16|III/III|I=IRON_INGOT",
	"S|@WHITE_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_WHITE", "S|@WHITE_STAINED_PANE|16|GGG/GGG|G=@WHITE_STAINED_GLASS", "S|@WHITE_CARPET|3|WW|W=@WHITE_WOOL",
	"S|@ORANGE_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_ORANGE", "S|@ORANGE_STAINED_PANE|16|GGG/GGG|G=@ORANGE_STAINED_GLASS", "S|@ORANGE_CARPET|3|WW|W=@ORANGE_WOOL",
	"S|@MAGENTA_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_MAGENTA", "S|@MAGENTA_STAINED_PANE|16|GGG/GGG|G=@MAGENTA_STAINED_GLASS", "S|@MAGENTA_CARPET|3|WW|W=@MAGENTA_WOOL",
	"S|@LIGHT_BLUE_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_LIGHT_BLUE", "S|@LIGHT_BLUE_STAINED_PANE|16|GGG/GGG|G=@LIGHT_BLUE_STAINED_GLASS", "S|@LIGHT_BLUE_CARPET|3|WW|W=@LIGHT_BLUE_WOOL",
	"S|@YELLOW_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_YELLOW", "S|@YELLOW_STAINED_PANE|16|GGG/GGG|G=@YELLOW_STAINED_GLASS", "S|@YELLOW_CARPET|3|WW|W=@YELLOW_WOOL",
	"S|@LIME_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_LIME", "S|@LIME_STAINED_PANE|16|GGG/GGG|G=@LIME_STAINED_GLASS", "S|@LIME_CARPET|3|WW|W=@LIME_WOOL",
	"S|@PINK_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_PINK", "S|@PINK_STAINED_PANE|16|GGG/GGG|G=@PINK_STAINED_GLASS", "S|@PINK_CARPET|3|WW|W=@PINK_WOOL",
	"S|@GRAY_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_GRAY", "S|@GRAY_STAINED_PANE|16|GGG/GGG|G=@GRAY_STAINED_GLASS", "S|@GRAY_CARPET|3|WW|W=@GRAY_WOOL",
	"S|@SILVER_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_SILVER", "S|@SILVER_STAINED_PANE|16|GGG/GGG|G=@SILVER_STAINED_GLASS", "S|@SILVER_CARPET|3|WW|W=@SILVER_WOOL",
	"S|@CYAN_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_CYAN", "S|@CYAN_STAINED_PANE|16|GGG/GGG|G=@CYAN_STAINED_GLASS", "S|@CYAN_CARPET|3|WW|W=@CYAN_WOOL",
	"S|@PURPLE_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_PURPLE", "S|@PURPLE_STAINED_PANE|16|GGG/GGG|G=@PURPLE_STAINED_GLASS", "S|@PURPLE_CARPET|3|WW|W=@PURPLE_WOOL",
	"S|@BLUE_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_BLUE", "S|@BLUE_STAINED_PANE|16|GGG/GGG|G=@BLUE_STAINED_GLASS", "S|@BLUE_CARPET|3|WW|W=@BLUE_WOOL",
	"S|@BROWN_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_BROWN", "S|@BROWN_STAINED_PANE|16|GGG/GGG|G=@BROWN_STAINED_GLASS", "S|@BROWN_CARPET|3|WW|W=@BROWN_WOOL",
	"S|@GREEN_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_GREEN", "S|@GREEN_STAINED_PANE|16|GGG/GGG|G=@GREEN_STAINED_GLASS", "S|@GREEN_CARPET|3|WW|W=@GREEN_WOOL",
	"S|@RED_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_RED", "S|@RED_STAINED_PANE|16|GGG/GGG|G=@RED_STAINED_GLASS", "S|@RED_CARPET|3|WW|W=@RED_WOOL",
	"S|@BLACK_STAINED_GLASS|8|GGG/GDG/GGG|G=@GLASS,D=DYE_BLACK", "S|@BLACK_STAINED_PANE|16|GGG/GGG|G=@BLACK_STAINED_GLASS", "S|@BLACK_CARPET|3|WW|W=@BLACK_WOOL",
	"S|@JACK_O_LANTERN|1|P/T|P=@PUMPKIN,T=@TORCH",
	"S|CAKE|1|MMM/SES/WWW|M=MILK_BUCKET,S=SUGAR,E=EGG,W=WHEAT",
	"S|CAULDRON|1|I I/I I/III|I=IRON_INGOT",
	"S|FLOWER_POT|1|B B/ B |B=BRICK",
	"S|@ENDER_CHEST|1|OOO/OEO/OOO|O=@OBSIDIAN,E=ENDER_EYE",
	"S|@BEACON|1|GGG/GSG/OOO|G=@GLASS,S=NETHER_STAR,O=@OBSIDIAN",
	"S|@REDSTONE_TORCH_ON|1|R/S|R=REDSTONE,S=STICK", "S|@LEVER|1|S/C|S=STICK,C=@COBBLESTONE",
	"N|@WOOD_BUTTON|1|#PLANKS", "S|@STONE_PLATE|1|SS|S=@STONE", "S|@WOOD_PLATE|1|PP|P=#PLANKS",
	"S|@GOLD_PLATE|1|GG|G=GOLD_INGOT", "S|@IRON_PLATE|1|II|I=IRON_INGOT",
	"S|REPEATER|1|TRT/SSS|T=@REDSTONE_TORCH_ON,R=REDSTONE,S=@STONE",
	"S|COMPARATOR|1| T /TQT/SSS|T=@REDSTONE_TORCH_ON,Q=QUARTZ,S=@STONE",
	"S|@PISTON|1|PPP/CIC/CRC|P=#PLANKS,C=@COBBLESTONE,I=IRON_INGOT,R=REDSTONE",
	"S|@STICKY_PISTON|1|S/P|S=SLIMEBALL,P=@PISTON",
	"S|@DISPENSER|1|CCC/CBC/CRC|C=@COBBLESTONE,B=BOW,R=REDSTONE",
	"S|@DROPPER|1|CCC/C C/CRC|C=@COBBLESTONE,R=REDSTONE",
	"S|@HOPPER|1|I I/IXI/ I |I=IRON_INGOT,X=@CHEST",
	"S|@DAYLIGHT_SENSOR|1|GGG/QQQ/WWW|G=@GLASS,Q=QUARTZ,W=#WOODSLAB",
	"S|@TRIPWIRE_HOOK|2|I/S/P|I=IRON_INGOT,S=STICK,P=#PLANKS",
	"S|@TRAPPED_CHEST|1|CH|C=@CHEST,H=@TRIPWIRE_HOOK",
	"S|@RAIL|16|I I/ISI/I I|I=IRON_INGOT,S=STICK",
	"S|@POWERED_RAIL|6|I I/ISI/IRI|I=GOLD_INGOT,S=STICK,R=REDSTONE",
	"S|@DETECTOR_RAIL|6|I I/IPI/IRI|I=IRON_INGOT,P=@STONE_PLATE,R=REDSTONE",
	"S|@ACTIVATOR_RAIL|6|ISI/ITI/ISI|I=IRON_INGOT,S=STICK,T=@REDSTONE_TORCH_ON",
	"S|HOPPER_MINECART|1|H/M|H=@HOPPER,M=MINECART",
	"N|DYE_YELLOW|2|@SUNFLOWER", "N|DYE_MAGENTA|2|@LILAC", "N|DYE_RED|2|@ROSE_BUSH", "N|DYE_PINK|2|@PEONY",
};

/* Reads an ingredient list or a pattern into a recipe. Returns 0 when a name is unknown. */
static int parse_recipe(const char *text, Recipe *r)
{
	const char *p = text, *q;
	char keys[16][2];
	u16 key_id[16];
	int key_count = 0, i, id;
	char kind = *p;
	memset(r, 0, sizeof *r);
	if (p[1] != '|') return 0;
	p += 2;
	q = strchr(p, '|');
	if (!q) return 0;
	id = name_id(p, (int)(q - p));
	if (id < 0) return 0;
	r->out = (u16)id;
	r->count = (u8)atoi(q + 1);
	p = strchr(q + 1, '|');
	if (!p) return 0;
	++p;
	if (kind == 'N') {
		r->shapeless = 1;
		while (*p) {
			q = p;
			while (*q && *q != ',') ++q;
			id = name_id(p, (int)(q - p));
			if (id < 0 || r->n >= 9) return 0;
			r->ing[r->n++] = (u16)id;
			p = *q ? q + 1 : q;
		}
		return r->n > 0;
	}
	{
		const char *pattern = p, *k = strchr(p, '|') + 1;
		int col = 0, row = 0, width = 0;
		while (*k) {
			const char *e = k + 2;
			while (*e && *e != ',') ++e;
			if (k[1] != '=' || key_count >= 16) return 0;
			id = name_id(k + 2, (int)(e - (k + 2)));
			if (id < 0) return 0;
			keys[key_count][0] = *k;
			key_id[key_count++] = (u16)id;
			k = *e ? e + 1 : e;
		}
		(void)keys;
		for (q = pattern; *q != '|'; ++q) {
			if (*q == '/') {
				if (col > width) width = col;
				col = 0;
				++row;
				continue;
			}
			if (row >= 3 || col >= 3) return 0;
			r->ing[row * 3 + col] = 0;
			if (*q != ' ') {
				for (i = 0; i < key_count && keys[i][0] != *q; ++i) {}
				if (i == key_count) return 0;
				r->ing[row * 3 + col] = key_id[i];
			}
			++col;
		}
		if (col > width) width = col;
		r->w = (u8)width;
		r->h = (u8)(row + 1);
		/* the 3 wide scratch layout is packed to w wide */
		{
			u16 packed[9] = {0};
			int x, y;
			for (y = 0; y < r->h; ++y)
				for (x = 0; x < r->w; ++x) packed[y * r->w + x] = r->ing[y * 3 + x];
			memcpy(r->ing, packed, sizeof packed);
		}
		return 1;
	}
}

static void recipes_init(void)
{
	size_t i;
	if (recipe_count) return;
	for (i = 0; i < sizeof recipe_text / sizeof recipe_text[0] && recipe_count < RECIPE_MAX; ++i)
		if (parse_recipe(recipe_text[i], &recipes[recipe_count])) ++recipe_count;
}

/* Uses spent of a wearable stack, from its wear byte (exact up to 255 uses, scaled above). */
static int stack_used(const ItemStack *s)
{
	int max = stack_durability(s->item);
	return max <= 255 ? s->wear : s->wear * max / 255;
}

static u8 wear_for_used(int item, int used)
{
	int max = stack_durability(item);
	if (used < 0) used = 0;
	if (used >= max) used = max - 1;
	return (u8)(max <= 255 ? used : used * 255 / max);
}

int stack_durability(int item)
{
	return is_block_item(item) ? 0 : item_def(item)->durability;
}

int recipe_find(const ItemStack *grid, int w, int h, ItemStack *out)
{
	int x, y, i, x0 = w, y0 = h, x1 = -1, y1 = -1, count = 0, first = -1, second = -1;
	recipes_init();
	for (y = 0; y < h; ++y)
		for (x = 0; x < w; ++x)
			if (grid[y * w + x].count) {
				if (x < x0) x0 = x;
				if (x > x1) x1 = x;
				if (y < y0) y0 = y;
				if (y > y1) y1 = y;
				if (first < 0) first = y * w + x; else if (second < 0) second = y * w + x;
				++count;
			}
	if (!count) return 0;
	memset(out, 0, sizeof *out);
	{
		/* RecipeFireworks. A rocket: a paper, up to three gunpowder and any stars. A star: one gunpowder, dyes, at most one shaping thing, a diamond for a trail, glowstone dust for a twinkle. Fading: a star and dyes. RecipesMapExtending: a map ringed with paper */
		int powder = 0, paper = 0, stars = 0, dyes = 0, maps = 0, other = 0, colour = -1, star = 0, shapes = 0, shape = STAR_SMALL, flags = 0, extras = 0;
		u16 colours = 0;
		u8 charges[ROCKET_STARS];
		for (i = 0; i < w * h; ++i) {
			const ItemStack *s = &grid[i];
			if (!s->count) continue;
			if (s->item == ITEM_GUNPOWDER) ++powder;
			else if (s->item == ITEM_PAPER) ++paper;
			else if (s->item == ITEM_FIREWORK_CHARGE) {
				Star had;
				if (stars < ROCKET_STARS && star_read(s->tag, &had)) charges[star++] = s->tag;
				++stars;
			} else if (mobs_dye_colour(s->item) >= 0) { ++dyes; colour = mobs_dye_colour(s->item); colours |= (u16)(1u << colour); }
			else if (s->item == ITEM_MAP) { ++maps; colour = s->wear; }
			else if (s->item == ITEM_DIAMOND) { ++extras; flags |= STAR_TRAIL; }
			else if (s->item == ITEM_GLOWSTONE_DUST) { ++extras; flags |= STAR_FLICKER; }
			else if (s->item == ITEM_FIRE_CHARGE) { ++shapes; shape = STAR_LARGE; }
			else if (s->item == ITEM_GOLD_NUGGET) { ++shapes; shape = STAR_STAR; }
			else if (s->item == ITEM_FEATHER) { ++shapes; shape = STAR_BURST; }
			else if (s->item >= ITEM_SKULL_CREEPER && s->item <= ITEM_SKULL_ZOMBIE) { ++shapes; shape = STAR_CREEPER; }
			else ++other;
		}
		if (!other && !maps && paper == 1 && powder >= 1 && powder <= 3 && !dyes && !shapes && !extras) {
			out->item = ITEM_FIREWORKS; out->count = 1; out->wear = (u8)powder; out->tag = rocket_write(charges, star);
			return 1;
		}
		if (!other && !maps && !paper && !stars && powder == 1 && dyes && shapes <= 1) {
			Star made = { (u8)shape, (u8)flags, colours, 0 };
			out->item = ITEM_FIREWORK_CHARGE; out->count = 1; out->tag = star_write(&made);
			return 1;
		}
		if (!other && !maps && !paper && !powder && stars == 1 && dyes && !shapes && !extras && star == 1) {
			Star made;
			star_read(charges[0], &made);
			made.fades = colours;
			out->item = ITEM_FIREWORK_CHARGE; out->count = 1; out->tag = star_write(&made);
			return 1;
		}
		if (maps == 1 && paper == 8 && count == 9 && w == 3 && grid[4].count && grid[4].item == ITEM_MAP && !(grid[4].wear & MAP_ZOOM)) {
			out->item = ITEM_MAP; out->count = 1; out->wear = (u8)(grid[4].wear | MAP_ZOOM);
			return 1;
		}
		/* RecipesMapCloning: one map and any number of empty ones give that many more of it */
		if (maps == 1) {
			int empty = 0;
			for (i = 0; i < w * h; ++i)
				if (grid[i].count && grid[i].item == ITEM_EMPTY_MAP) ++empty;
			if (empty && empty + 1 == count) {
				out->item = ITEM_MAP; out->count = (u8)(empty + 1); out->wear = (u8)colour;
				return 1;
			}
		}
	}
	{
		/* RecipeBookCloning: one written book and any books and quills give that many copies and one, all of them the same */
		int written = 0, blank = 0, at = 0;
		for (i = 0; i < w * h; ++i) {
			if (!grid[i].count) continue;
			if (grid[i].item == ITEM_WRITTEN_BOOK) { ++written; at = i; }
			else if (grid[i].item == ITEM_WRITABLE_BOOK) ++blank;
		}
		if (written == 1 && blank && blank + 1 == count) {
			*out = grid[at];
			out->count = (u8)(blank + 1);
			return 1;
		}
	}
	{
		/* RecipesArmorDyes: one leather piece and any number of dyes */
		int piece = -1, dyes = 0, wool[9], other = 0;
		for (i = 0; i < w * h; ++i) {
			if (!grid[i].count) continue;
			if (is_leather_armor(grid[i].item) && piece < 0) piece = i;
			else if (mobs_dye_colour(grid[i].item) >= 0 && dyes < 9) wool[dyes++] = mobs_dye_colour(grid[i].item);
			else ++other;
		}
		if (piece >= 0 && dyes && !other) {
			*out = grid[piece];
			out->count = 1;
			out->tag = leather_dye(grid[piece].tag, wool, dyes);
			return 1;
		}
	}
	if (count == 2) {
		const ItemStack *a = &grid[first], *b = &grid[second];
		int dye = mobs_dye_colour(a->item) >= 0 ? a->item : mobs_dye_colour(b->item) >= 0 ? b->item : -1;
		const ItemStack *other = dye == a->item ? b : a;
		if (a->item == b->item && stack_durability(a->item) && a->count == 1 && b->count == 1) {
			/* two worn tools or armour pieces join into one, with 5 percent of the maximum added */
			int max = stack_durability(a->item), left = (max - stack_used(a)) + (max - stack_used(b)) + max * 5 / 100;
			out->item = a->item; out->count = 1;
			out->wear = wear_for_used(a->item, max - (left > max ? max : left));
			return 1;
		}
		if (dye >= 0 && other->item == BLOCK_WHITE_WOOL) {
			/* only white wool takes a dye */
			out->item = (u16)(BLOCK_WHITE_WOOL + mobs_dye_colour(dye)); out->count = 1;
			return 1;
		}
	}
	for (i = 0; i < recipe_count; ++i) {
		const Recipe *r = &recipes[i];
		if (r->shapeless) {
			int used[9] = {0}, k, j, ok = 1;
			if (r->n != count) continue;
			for (k = 0; k < r->n && ok; ++k) {
				for (j = 0; j < w * h; ++j)
					if (!used[j] && grid[j].count && ing_match(r->ing[k], grid[j].item)) { used[j] = 1; break; }
				if (j == w * h) ok = 0;
			}
			if (ok) { out->item = r->out; out->count = r->count; return 1; }
			continue;
		}
		if (r->w != x1 - x0 + 1 || r->h != y1 - y0 + 1) continue;
		{
			int mirror, ok = 0;
			for (mirror = 0; mirror < 2 && !ok; ++mirror) {
				int cx, cy, good = 1;
				for (cy = 0; cy < r->h && good; ++cy)
					for (cx = 0; cx < r->w && good; ++cx) {
						int rx = mirror ? r->w - 1 - cx : cx;
						int want = r->ing[cy * r->w + rx];
						const ItemStack *have = &grid[(y0 + cy) * w + x0 + cx];
						if (!want) good = !have->count;
						else good = have->count && ing_match(want, have->item);
					}
				ok = good;
			}
			if (ok) { out->item = r->out; out->count = r->count; return 1; }
		}
	}
	return 0;
}

void recipe_take(ItemStack *grid, int count)
{
	int i;
	for (i = 0; i < count; ++i) {
		if (!grid[i].count) continue;
		if (grid[i].item == ITEM_MILK_BUCKET) {
			/* SlotCrafting: the bucket is left over. A milk bucket never stacks, so its square is free to keep it. */
			memset(&grid[i], 0, sizeof grid[i]);
			grid[i].item = ITEM_BUCKET;
			grid[i].count = 1;
			if (!inventory_give_stack(&grid[i])) memset(&grid[i], 0, sizeof grid[i]);
			continue;
		}
		if (--grid[i].count == 0) { grid[i].item = BLOCK_AIR; grid[i].wear = 0; }
	}
}

typedef struct { u16 in, out; u8 count; u8 xp; } Smelt;
static const Smelt smelts[] = {
	{ BLOCK_IRON_ORE, ITEM_IRON_INGOT, 1, 70 }, { BLOCK_GOLD_ORE, ITEM_GOLD_INGOT, 1, 100 }, { BLOCK_DIAMOND_ORE, ITEM_DIAMOND, 1, 100 },
	{ BLOCK_EMERALD_ORE, ITEM_EMERALD, 1, 100 }, { BLOCK_COAL_ORE, ITEM_COAL, 1, 10 }, { BLOCK_REDSTONE_ORE, ITEM_REDSTONE, 1, 70 },
	{ BLOCK_LAPIS_ORE, ITEM_DYE_BLUE, 1, 20 }, { BLOCK_QUARTZ_ORE, ITEM_QUARTZ, 1, 20 }, { BLOCK_SAND, BLOCK_GLASS, 1, 10 }, { BLOCK_RED_SAND, BLOCK_GLASS, 1, 10 },
	{ BLOCK_COBBLESTONE, BLOCK_STONE, 1, 10 }, { BLOCK_CLAY, BLOCK_TERRACOTTA, 1, 35 },
	{ BLOCK_NETHERRACK, ITEM_NETHER_BRICK, 1, 10 }, { BLOCK_CACTUS, ITEM_DYE_GREEN, 1, 20 }, { ITEM_CLAY_BALL, ITEM_BRICK, 1, 30 },
	{ ITEM_RAW_PORKCHOP, ITEM_COOKED_PORKCHOP, 1, 35 }, { ITEM_RAW_BEEF, ITEM_COOKED_BEEF, 1, 35 }, { ITEM_RAW_CHICKEN, ITEM_COOKED_CHICKEN, 1, 35 },
	{ ITEM_RAW_COD, ITEM_COOKED_COD, 1, 35 }, { ITEM_RAW_SALMON, ITEM_COOKED_SALMON, 1, 35 }, { ITEM_POTATO, ITEM_BAKED_POTATO, 1, 35 },
};

int smelt_lookup(int item, int *out_item, int *out_count, int *xp)
{
	size_t i;
	int k;
	for (k = 0; k < 6; ++k)
		if (log_blocks[k] == item) { *out_item = ITEM_CHARCOAL; *out_count = 1; *xp = 15; return 1; }
	for (i = 0; i < sizeof smelts / sizeof smelts[0]; ++i) {
		if (smelts[i].in != item || !smelts[i].count) continue;
		*out_item = smelts[i].out; *out_count = smelts[i].count; *xp = smelts[i].xp;
		return 1;
	}
	return 0;
}

int item_fuel_time(int item)
{
	int k;
	if (!is_block_item(item)) return item_def(item)->fuel;
	for (k = 0; k < 6; ++k)
		if (log_blocks[k] == item || plank_blocks[k] == item) return 300;
	if (item == BLOCK_COAL_BLOCK) return 16000;
	if (item == BLOCK_OAK_FENCE || item == BLOCK_TRAPDOOR || item == BLOCK_FENCE_GATE || item == BLOCK_CRAFTING_TABLE || item == BLOCK_CHEST || item == BLOCK_BOOKSHELF || item == BLOCK_NOTEBLOCK || item == BLOCK_JUKEBOX || item == BLOCK_OAK_STAIRS) return 300;
	if (item >= BLOCK_OAK_SLAB && item <= BLOCK_DARK_OAK_SLAB_TOP) return 150;
	if (item >= BLOCK_OAK_SAPLING && item <= BLOCK_DARK_OAK_SAPLING) return 100;
	if (item == BLOCK_BROWN_MUSHROOM_BLOCK || item == BLOCK_RED_MUSHROOM_BLOCK || item == BLOCK_MUSHROOM_STEM || item == BLOCK_WOOD_PLATE || item == BLOCK_TRAPPED_CHEST || item == BLOCK_DAYLIGHT_SENSOR) return 300;
	if (item >= BLOCK_SPRUCE_STAIRS && item <= BLOCK_DARK_OAK_STAIRS) return 300;
	if (item == BLOCK_ACACIA_SAPLING) return 100;
	return 0;
}

/* Where the game's name for a block or item (1.7.10 en_US.lang) is not its id in words. */
static const struct { u16 id; const char *name; } game_names[] = {
	{ ITEM_COOKED_BEEF, "Steak" }, { ITEM_WRITABLE_BOOK, "Book and Quill" }, { ITEM_MILK_BUCKET, "Milk" }, { ITEM_CARROT_ON_A_STICK, "Carrot on a Stick" },
	{ ITEM_CHAINMAIL_BOOTS, "Chain Boots" }, { ITEM_CHAINMAIL_CHESTPLATE, "Chain Chestplate" }, { ITEM_CHAINMAIL_HELMET, "Chain Helmet" }, { ITEM_CHAINMAIL_LEGGINGS, "Chain Leggings" },
	{ ITEM_CLAY_BALL, "Clay" }, { ITEM_DYE_BLACK, "Ink Sac" }, { ITEM_DYE_BLUE, "Lapis Lazuli" }, { ITEM_DYE_BROWN, "Cocoa Beans" }, { ITEM_DYE_CYAN, "Cyan Dye" },
	{ ITEM_DYE_GRAY, "Gray Dye" }, { ITEM_DYE_GREEN, "Cactus Green" }, { ITEM_DYE_LIGHT_BLUE, "Light Blue Dye" }, { ITEM_DYE_LIME, "Lime Dye" }, { ITEM_DYE_MAGENTA, "Magenta Dye" },
	{ ITEM_DYE_ORANGE, "Orange Dye" }, { ITEM_DYE_PINK, "Pink Dye" }, { ITEM_DYE_PURPLE, "Purple Dye" }, { ITEM_DYE_RED, "Rose Red" }, { ITEM_DYE_SILVER, "Light Gray Dye" },
	{ ITEM_DYE_WHITE, "Bone Meal" }, { ITEM_DYE_YELLOW, "Dandelion Yellow" }, { ITEM_ENDER_EYE, "Eye of Ender" }, { ITEM_EXPERIENCE_BOTTLE, "Bottle o' Enchanting" },
	{ ITEM_FIREWORKS, "Firework Rocket" }, { ITEM_FIREWORK_CHARGE, "Firework Star" }, { ITEM_COOKED_COD, "Cooked Fish" }, { ITEM_RAW_COD, "Raw Fish" },
	{ ITEM_FLINT_AND_STEEL, "Flint and Steel" }, { ITEM_GOLD_AXE, "Golden Axe" }, { ITEM_GOLD_BOOTS, "Golden Boots" }, { ITEM_GOLD_CHESTPLATE, "Golden Chestplate" },
	{ ITEM_GOLD_HELMET, "Golden Helmet" }, { ITEM_GOLD_HOE, "Golden Hoe" }, { ITEM_GOLD_LEGGINGS, "Golden Leggings" }, { ITEM_GOLD_PICKAXE, "Golden Pickaxe" },
	{ ITEM_GOLD_SHOVEL, "Golden Shovel" }, { ITEM_GOLD_SWORD, "Golden Sword" }, { ITEM_FRAME, "Item Frame" }, { ITEM_LEATHER_CHESTPLATE, "Leather Tunic" },
	{ ITEM_LEATHER_HELMET, "Leather Cap" }, { ITEM_LEATHER_LEGGINGS, "Leather Pants" }, { ITEM_MELON_SLICE, "Melon" }, { ITEM_CHEST_MINECART, "Minecart with Chest" },
	{ ITEM_COMMAND_BLOCK_MINECART, "Minecart with Command Block" }, { ITEM_FURNACE_MINECART, "Minecart with Furnace" }, { ITEM_HOPPER_MINECART, "Minecart with Hopper" },
	{ ITEM_TNT_MINECART, "Minecart with TNT" }, { ITEM_QUARTZ, "Nether Quartz" }, { ITEM_RECORD_11, "Music Disc" }, { ITEM_RECORD_13, "Music Disc" }, { ITEM_RECORD_BLOCKS, "Music Disc" },
	{ ITEM_RECORD_CAT, "Music Disc" }, { ITEM_RECORD_CHIRP, "Music Disc" }, { ITEM_RECORD_FAR, "Music Disc" }, { ITEM_RECORD_MALL, "Music Disc" }, { ITEM_RECORD_MELLOHI, "Music Disc" },
	{ ITEM_RECORD_STAL, "Music Disc" }, { ITEM_RECORD_STRAD, "Music Disc" }, { ITEM_RECORD_WAIT, "Music Disc" }, { ITEM_RECORD_WARD, "Music Disc" }, { ITEM_WHEAT_SEEDS, "Seeds" },
	{ ITEM_SKULL_CREEPER, "Creeper Head" }, { ITEM_SKULL_SKELETON, "Skeleton Skull" }, { ITEM_SKULL_STEVE, "Head" }, { ITEM_SKULL_WITHER, "Wither Skeleton Skull" },
	{ ITEM_SKULL_ZOMBIE, "Zombie Head" }, { ITEM_SPAWN_EGG_PIG, "Spawn Pig" }, { ITEM_SPAWN_EGG_COW, "Spawn Cow" }, { ITEM_SPAWN_EGG_SHEEP, "Spawn Sheep" },
	{ ITEM_SPAWN_EGG_CHICKEN, "Spawn Chicken" }, { ITEM_SPAWN_EGG_ZOMBIE, "Spawn Zombie" }, { ITEM_SPAWN_EGG_SKELETON, "Spawn Skeleton" }, { ITEM_SPAWN_EGG_CREEPER, "Spawn Creeper" },
	{ ITEM_SPAWN_EGG_SPIDER, "Spawn Spider" }, { ITEM_SPAWN_EGG_WOLF, "Spawn Wolf" }, { ITEM_SPAWN_EGG_OCELOT, "Spawn Ocelot" }, { ITEM_SPAWN_EGG_ENDERMAN, "Spawn Enderman" },
	{ ITEM_SPAWN_EGG_CAVE_SPIDER, "Spawn Cave Spider" }, { ITEM_SPAWN_EGG_SILVERFISH, "Spawn Silverfish" }, { ITEM_SPAWN_EGG_ZOMBIE_PIGMAN, "Spawn Zombie Pigman" },
	{ ITEM_SPAWN_EGG_SQUID, "Spawn Squid" }, { ITEM_SPAWN_EGG_MOOSHROOM, "Spawn Mooshroom" }, { ITEM_SPAWN_EGG_BAT, "Spawn Bat" }, { ITEM_SPAWN_EGG_SLIME, "Spawn Slime" },
	{ ITEM_SPAWN_EGG_MAGMA_CUBE, "Spawn Magma Cube" }, { ITEM_SPAWN_EGG_GHAST, "Spawn Ghast" }, { ITEM_SPAWN_EGG_BLAZE, "Spawn Blaze" }, { ITEM_SPAWN_EGG_VILLAGER, "Spawn Villager" },
	{ ITEM_SPAWN_EGG_HORSE, "Spawn Horse" }, { ITEM_SPAWN_EGG_WITCH, "Spawn Witch" }, { ITEM_SPAWN_EGG_GIANT, "Spawn Giant" }, { ITEM_SPAWN_EGG_WITHER, "Spawn Wither" },
	{ ITEM_SPAWN_EGG_ENDER_DRAGON, "Spawn Ender Dragon" }, { ITEM_SPAWN_EGG_ENDER_CRYSTAL, "Spawn Ender Crystal" }, { ITEM_SPAWN_EGG_WITHER_SKELETON, "Spawn Wither Skeleton" },
	{ ITEM_COMPASS_1, "Compass" }, { ITEM_COMPASS_2, "Compass" }, { ITEM_COMPASS_3, "Compass" }, { ITEM_COMPASS_4, "Compass" }, { ITEM_COMPASS_5, "Compass" }, { ITEM_COMPASS_6, "Compass" },
	{ ITEM_COMPASS_7, "Compass" }, { ITEM_COMPASS_8, "Compass" }, { ITEM_COMPASS_9, "Compass" }, { ITEM_COMPASS_10, "Compass" }, { ITEM_COMPASS_11, "Compass" }, { ITEM_COMPASS_12, "Compass" },
	{ ITEM_COMPASS_13, "Compass" }, { ITEM_COMPASS_14, "Compass" }, { ITEM_COMPASS_15, "Compass" }, { ITEM_CLOCK_1, "Clock" }, { ITEM_CLOCK_2, "Clock" }, { ITEM_CLOCK_3, "Clock" },
	{ ITEM_CLOCK_4, "Clock" }, { ITEM_CLOCK_5, "Clock" }, { ITEM_CLOCK_6, "Clock" }, { ITEM_CLOCK_7, "Clock" }, { ITEM_CLOCK_8, "Clock" }, { ITEM_CLOCK_9, "Clock" },
	{ ITEM_CLOCK_10, "Clock" }, { ITEM_CLOCK_11, "Clock" }, { ITEM_CLOCK_12, "Clock" }, { ITEM_CLOCK_13, "Clock" }, { ITEM_CLOCK_14, "Clock" }, { ITEM_CLOCK_15, "Clock" },
	{ ITEM_ENCHANTED_GOLDEN_APPLE, "Golden Apple" }, { ITEM_SPAWN_EGG_SKELETON_HORSE, "Spawn Skeleton Horse" }, { ITEM_SPAWN_EGG_ZOMBIE_HORSE, "Spawn Zombie Horse" },
	{ ITEM_REPEATER, "Redstone Repeater" }, { ITEM_COMPARATOR, "Redstone Comparator" }, { BLOCK_GRASS, "Grass Block" }, { BLOCK_SNOWY_GRASS, "Grass Block" },
	{ BLOCK_LAPIS_ORE, "Lapis Lazuli Ore" }, { BLOCK_LOG, "Oak Wood" }, { BLOCK_TERRACOTTA, "Hardened Clay" }, { BLOCK_OAK_PLANKS, "Oak Wood Planks" },
	{ BLOCK_SPRUCE_PLANKS, "Spruce Wood Planks" }, { BLOCK_BIRCH_PLANKS, "Birch Wood Planks" }, { BLOCK_JUNGLE_PLANKS, "Jungle Wood Planks" }, { BLOCK_ACACIA_PLANKS, "Acacia Wood Planks" },
	{ BLOCK_DARK_OAK_PLANKS, "Dark Oak Wood Planks" }, { BLOCK_LAPIS_BLOCK, "Lapis Lazuli Block" }, { BLOCK_CARVED_SANDSTONE, "Chiseled Sandstone" }, { BLOCK_NOTEBLOCK, "Note Block" },
	{ BLOCK_WHITE_WOOL, "Wool" }, { BLOCK_SILVER_WOOL, "Light Gray Wool" }, { BLOCK_GOLD_BLOCK, "Block of Gold" }, { BLOCK_IRON_BLOCK, "Block of Iron" }, { BLOCK_TNT, "TNT" },
	{ BLOCK_MOSSY_COBBLESTONE, "Moss Stone" }, { BLOCK_MOB_SPAWNER, "Monster Spawner" }, { BLOCK_DIAMOND_BLOCK, "Block of Diamond" }, { BLOCK_STONEBRICK, "Stone Bricks" },
	{ BLOCK_MOSSY_STONEBRICK, "Mossy Stone Bricks" }, { BLOCK_CRACKED_STONEBRICK, "Cracked Stone Bricks" }, { BLOCK_CARVED_STONEBRICK, "Chiseled Stone Bricks" },
	{ BLOCK_REDSTONE_LAMP_OFF, "Redstone Lamp" }, { BLOCK_REDSTONE_LAMP_ON, "Redstone Lamp" }, { BLOCK_EMERALD_BLOCK, "Block of Emerald" }, { BLOCK_REDSTONE_BLOCK, "Block of Redstone" },
	{ BLOCK_QUARTZ_ORE, "Nether Quartz Ore" }, { BLOCK_QUARTZ_BLOCK, "Block of Quartz" }, { BLOCK_CHISELED_QUARTZ, "Chiseled Quartz Block" }, { BLOCK_QUARTZ_PILLAR, "Pillar Quartz Block" }, { BLOCK_REDSTONE_ORE_LIT, "Redstone Ore" }, { BLOCK_WHITE_CLAY, "White Stained Clay" }, { BLOCK_ORANGE_CLAY, "Orange Stained Clay" },
	{ BLOCK_MAGENTA_CLAY, "Magenta Stained Clay" }, { BLOCK_LIGHT_BLUE_CLAY, "Light Blue Stained Clay" }, { BLOCK_YELLOW_CLAY, "Yellow Stained Clay" },
	{ BLOCK_LIME_CLAY, "Lime Stained Clay" }, { BLOCK_PINK_CLAY, "Pink Stained Clay" }, { BLOCK_GRAY_CLAY, "Gray Stained Clay" }, { BLOCK_SILVER_CLAY, "Light Gray Stained Clay" },
	{ BLOCK_CYAN_CLAY, "Cyan Stained Clay" }, { BLOCK_PURPLE_CLAY, "Purple Stained Clay" }, { BLOCK_BLUE_CLAY, "Blue Stained Clay" }, { BLOCK_BROWN_CLAY, "Brown Stained Clay" },
	{ BLOCK_GREEN_CLAY, "Green Stained Clay" }, { BLOCK_RED_CLAY, "Red Stained Clay" }, { BLOCK_BLACK_CLAY, "Black Stained Clay" }, { BLOCK_HAY_BLOCK, "Hay Bale" },
	{ BLOCK_COAL_BLOCK, "Block of Coal" }, { BLOCK_BIRCH_LOG, "Birch Wood" }, { BLOCK_SPRUCE_LOG, "Spruce Wood" }, { BLOCK_JUNGLE_LOG, "Jungle Wood" }, { BLOCK_ACACIA_LOG, "Acacia Wood" },
	{ BLOCK_DARK_OAK_LOG, "Dark Oak Wood" }, { BLOCK_TALL_GRASS, "Grass" }, { BLOCK_ROSE, "Poppy" }, { BLOCK_RED_MUSHROOM, "Mushroom" }, { BLOCK_BROWN_MUSHROOM, "Mushroom" },
	{ BLOCK_LEAVES, "Oak Leaves" }, { BLOCK_SUGAR_CANE, "Sugar Canes" }, { BLOCK_HOUSTONIA, "Azure Bluet" }, { BLOCK_TORCH_WEST, "Torch" }, { BLOCK_TORCH_EAST, "Torch" }, { BLOCK_TORCH_NORTH, "Torch" },
	{ BLOCK_TORCH_SOUTH, "Torch" }, { BLOCK_LADDER_WEST, "Ladder" }, { BLOCK_LADDER_EAST, "Ladder" }, { BLOCK_LADDER_NORTH, "Ladder" }, { BLOCK_LADDER_SOUTH, "Ladder" },
	{ BLOCK_VINE, "Vines" }, { BLOCK_VINE_WEST, "Vines" }, { BLOCK_VINE_EAST, "Vines" }, { BLOCK_VINE_NORTH, "Vines" }, { BLOCK_VINE_SOUTH, "Vines" }, { BLOCK_WATER_SOURCE, "Water" },
	{ BLOCK_WATER_FLOW_1, "Water" }, { BLOCK_WATER_FLOW_2, "Water" }, { BLOCK_WATER_FLOW_3, "Water" }, { BLOCK_WATER_FLOW_4, "Water" }, { BLOCK_WATER_FLOW_5, "Water" },
	{ BLOCK_WATER_FLOW_6, "Water" }, { BLOCK_WATER_FLOW_7, "Water" }, { BLOCK_LAVA_SOURCE, "Lava" }, { BLOCK_LAVA_FLOW_1, "Lava" }, { BLOCK_LAVA_FLOW_2, "Lava" },
	{ BLOCK_LAVA_FLOW_3, "Lava" }, { BLOCK_LAVA_FLOW_4, "Lava" }, { BLOCK_LAVA_FLOW_5, "Lava" }, { BLOCK_LAVA_FLOW_6, "Lava" }, { BLOCK_LAVA_FLOW_7, "Lava" }, { BLOCK_SNOW_LAYER, "Snow" },
	{ BLOCK_STONE_SLAB_TOP, "Stone Slab" }, { BLOCK_OAK_SLAB, "Oak Wood Slab" }, { BLOCK_OAK_SLAB_TOP, "Oak Wood Slab" }, { BLOCK_SPRUCE_SLAB, "Spruce Wood Slab" },
	{ BLOCK_SPRUCE_SLAB_TOP, "Spruce Wood Slab" }, { BLOCK_BIRCH_SLAB, "Birch Wood Slab" }, { BLOCK_BIRCH_SLAB_TOP, "Birch Wood Slab" }, { BLOCK_JUNGLE_SLAB, "Jungle Wood Slab" },
	{ BLOCK_JUNGLE_SLAB_TOP, "Jungle Wood Slab" }, { BLOCK_ACACIA_SLAB, "Acacia Wood Slab" }, { BLOCK_ACACIA_SLAB_TOP, "Acacia Wood Slab" }, { BLOCK_DARK_OAK_SLAB, "Dark Oak Wood Slab" },
	{ BLOCK_DARK_OAK_SLAB_TOP, "Dark Oak Wood Slab" }, { BLOCK_COBBLE_SLAB, "Cobblestone Slab" }, { BLOCK_COBBLE_SLAB_TOP, "Cobblestone Slab" }, { BLOCK_SANDSTONE_SLAB_TOP, "Sandstone Slab" },
	{ BLOCK_BRICK_SLAB, "Bricks Slab" }, { BLOCK_BRICK_SLAB_TOP, "Bricks Slab" }, { BLOCK_OAK_STAIRS, "Oak Wood Stairs" }, { BLOCK_OAK_STAIRS_WEST_TOP, "Oak Wood Stairs" },
	{ BLOCK_OAK_STAIRS_EAST, "Oak Wood Stairs" }, { BLOCK_OAK_STAIRS_EAST_TOP, "Oak Wood Stairs" }, { BLOCK_OAK_STAIRS_NORTH, "Oak Wood Stairs" },
	{ BLOCK_OAK_STAIRS_NORTH_TOP, "Oak Wood Stairs" }, { BLOCK_OAK_STAIRS_SOUTH, "Oak Wood Stairs" }, { BLOCK_OAK_STAIRS_SOUTH_TOP, "Oak Wood Stairs" },
	{ BLOCK_COBBLE_STAIRS, "Stone Stairs" }, { BLOCK_COBBLE_STAIRS_WEST_TOP, "Stone Stairs" }, { BLOCK_COBBLE_STAIRS_EAST, "Stone Stairs" }, { BLOCK_COBBLE_STAIRS_EAST_TOP, "Stone Stairs" },
	{ BLOCK_COBBLE_STAIRS_NORTH, "Stone Stairs" }, { BLOCK_COBBLE_STAIRS_NORTH_TOP, "Stone Stairs" }, { BLOCK_COBBLE_STAIRS_SOUTH, "Stone Stairs" },
	{ BLOCK_COBBLE_STAIRS_SOUTH_TOP, "Stone Stairs" }, { BLOCK_SANDSTONE_STAIRS_WEST_TOP, "Sandstone Stairs" }, { BLOCK_SANDSTONE_STAIRS_EAST, "Sandstone Stairs" },
	{ BLOCK_SANDSTONE_STAIRS_EAST_TOP, "Sandstone Stairs" }, { BLOCK_SANDSTONE_STAIRS_NORTH, "Sandstone Stairs" }, { BLOCK_SANDSTONE_STAIRS_NORTH_TOP, "Sandstone Stairs" },
	{ BLOCK_SANDSTONE_STAIRS_SOUTH, "Sandstone Stairs" }, { BLOCK_SANDSTONE_STAIRS_SOUTH_TOP, "Sandstone Stairs" }, { BLOCK_BRICK_STAIRS_WEST_TOP, "Brick Stairs" },
	{ BLOCK_BRICK_STAIRS_EAST, "Brick Stairs" }, { BLOCK_BRICK_STAIRS_EAST_TOP, "Brick Stairs" }, { BLOCK_BRICK_STAIRS_NORTH, "Brick Stairs" },
	{ BLOCK_BRICK_STAIRS_NORTH_TOP, "Brick Stairs" }, { BLOCK_BRICK_STAIRS_SOUTH, "Brick Stairs" }, { BLOCK_BRICK_STAIRS_SOUTH_TOP, "Brick Stairs" }, { BLOCK_OAK_FENCE, "Fence" },
	{ BLOCK_OAK_DOOR, "Wooden Door" }, { BLOCK_STONE_BUTTON, "Button" }, { BLOCK_SIGN_STANDING, "Sign" }, { BLOCK_SIGN_WALL, "Sign" }, { BLOCK_ENCHANTING_TABLE, "Enchantment Table" },
	{ BLOCK_NETHER_WART_CROP, "Nether Wart" }, { BLOCK_BROWN_MUSHROOM_BLOCK, "Mushroom" }, { BLOCK_RED_MUSHROOM_BLOCK, "Mushroom" }, { BLOCK_MUSHROOM_STEM, "Mushroom" },
	{ BLOCK_ANVIL_X, "Anvil" }, { BLOCK_FURNACE_LIT, "Furnace" }, { BLOCK_SPRUCE_STAIRS, "Spruce Wood Stairs" }, { BLOCK_SPRUCE_STAIRS_WEST_TOP, "Spruce Wood Stairs" },
	{ BLOCK_SPRUCE_STAIRS_EAST, "Spruce Wood Stairs" }, { BLOCK_SPRUCE_STAIRS_EAST_TOP, "Spruce Wood Stairs" }, { BLOCK_SPRUCE_STAIRS_NORTH, "Spruce Wood Stairs" },
	{ BLOCK_SPRUCE_STAIRS_NORTH_TOP, "Spruce Wood Stairs" }, { BLOCK_SPRUCE_STAIRS_SOUTH, "Spruce Wood Stairs" }, { BLOCK_SPRUCE_STAIRS_SOUTH_TOP, "Spruce Wood Stairs" },
	{ BLOCK_BIRCH_STAIRS, "Birch Wood Stairs" }, { BLOCK_BIRCH_STAIRS_WEST_TOP, "Birch Wood Stairs" }, { BLOCK_BIRCH_STAIRS_EAST, "Birch Wood Stairs" },
	{ BLOCK_BIRCH_STAIRS_EAST_TOP, "Birch Wood Stairs" }, { BLOCK_BIRCH_STAIRS_NORTH, "Birch Wood Stairs" }, { BLOCK_BIRCH_STAIRS_NORTH_TOP, "Birch Wood Stairs" },
	{ BLOCK_BIRCH_STAIRS_SOUTH, "Birch Wood Stairs" }, { BLOCK_BIRCH_STAIRS_SOUTH_TOP, "Birch Wood Stairs" }, { BLOCK_JUNGLE_STAIRS, "Jungle Wood Stairs" },
	{ BLOCK_JUNGLE_STAIRS_WEST_TOP, "Jungle Wood Stairs" }, { BLOCK_JUNGLE_STAIRS_EAST, "Jungle Wood Stairs" }, { BLOCK_JUNGLE_STAIRS_EAST_TOP, "Jungle Wood Stairs" },
	{ BLOCK_JUNGLE_STAIRS_NORTH, "Jungle Wood Stairs" }, { BLOCK_JUNGLE_STAIRS_NORTH_TOP, "Jungle Wood Stairs" }, { BLOCK_JUNGLE_STAIRS_SOUTH, "Jungle Wood Stairs" },
	{ BLOCK_JUNGLE_STAIRS_SOUTH_TOP, "Jungle Wood Stairs" }, { BLOCK_ACACIA_STAIRS, "Acacia Wood Stairs" }, { BLOCK_ACACIA_STAIRS_WEST_TOP, "Acacia Wood Stairs" },
	{ BLOCK_ACACIA_STAIRS_EAST, "Acacia Wood Stairs" }, { BLOCK_ACACIA_STAIRS_EAST_TOP, "Acacia Wood Stairs" }, { BLOCK_ACACIA_STAIRS_NORTH, "Acacia Wood Stairs" },
	{ BLOCK_ACACIA_STAIRS_NORTH_TOP, "Acacia Wood Stairs" }, { BLOCK_ACACIA_STAIRS_SOUTH, "Acacia Wood Stairs" }, { BLOCK_ACACIA_STAIRS_SOUTH_TOP, "Acacia Wood Stairs" },
	{ BLOCK_DARK_OAK_STAIRS, "Dark Oak Wood Stairs" }, { BLOCK_DARK_OAK_STAIRS_WEST_TOP, "Dark Oak Wood Stairs" }, { BLOCK_DARK_OAK_STAIRS_EAST, "Dark Oak Wood Stairs" },
	{ BLOCK_DARK_OAK_STAIRS_EAST_TOP, "Dark Oak Wood Stairs" }, { BLOCK_DARK_OAK_STAIRS_NORTH, "Dark Oak Wood Stairs" }, { BLOCK_DARK_OAK_STAIRS_NORTH_TOP, "Dark Oak Wood Stairs" },
	{ BLOCK_DARK_OAK_STAIRS_SOUTH, "Dark Oak Wood Stairs" }, { BLOCK_DARK_OAK_STAIRS_SOUTH_TOP, "Dark Oak Wood Stairs" }, { BLOCK_STONE_BRICK_STAIRS_WEST_TOP, "Stone Brick Stairs" },
	{ BLOCK_STONE_BRICK_STAIRS_EAST, "Stone Brick Stairs" }, { BLOCK_STONE_BRICK_STAIRS_EAST_TOP, "Stone Brick Stairs" }, { BLOCK_STONE_BRICK_STAIRS_NORTH, "Stone Brick Stairs" },
	{ BLOCK_STONE_BRICK_STAIRS_NORTH_TOP, "Stone Brick Stairs" }, { BLOCK_STONE_BRICK_STAIRS_SOUTH, "Stone Brick Stairs" }, { BLOCK_STONE_BRICK_STAIRS_SOUTH_TOP, "Stone Brick Stairs" },
	{ BLOCK_NETHER_BRICK_STAIRS_WEST_TOP, "Nether Brick Stairs" }, { BLOCK_NETHER_BRICK_STAIRS_EAST, "Nether Brick Stairs" }, { BLOCK_NETHER_BRICK_STAIRS_EAST_TOP, "Nether Brick Stairs" },
	{ BLOCK_NETHER_BRICK_STAIRS_NORTH, "Nether Brick Stairs" }, { BLOCK_NETHER_BRICK_STAIRS_NORTH_TOP, "Nether Brick Stairs" }, { BLOCK_NETHER_BRICK_STAIRS_SOUTH, "Nether Brick Stairs" },
	{ BLOCK_NETHER_BRICK_STAIRS_SOUTH_TOP, "Nether Brick Stairs" }, { BLOCK_QUARTZ_STAIRS_WEST_TOP, "Quartz Stairs" }, { BLOCK_QUARTZ_STAIRS_EAST, "Quartz Stairs" },
	{ BLOCK_QUARTZ_STAIRS_EAST_TOP, "Quartz Stairs" }, { BLOCK_QUARTZ_STAIRS_NORTH, "Quartz Stairs" }, { BLOCK_QUARTZ_STAIRS_NORTH_TOP, "Quartz Stairs" },
	{ BLOCK_QUARTZ_STAIRS_SOUTH, "Quartz Stairs" }, { BLOCK_QUARTZ_STAIRS_SOUTH_TOP, "Quartz Stairs" }, { BLOCK_STONE_BRICK_SLAB, "Stone Bricks Slab" },
	{ BLOCK_STONE_BRICK_SLAB_TOP, "Stone Bricks Slab" }, { BLOCK_NETHER_BRICK_SLAB_TOP, "Nether Brick Slab" }, { BLOCK_QUARTZ_SLAB_TOP, "Quartz Slab" },
	{ BLOCK_COBBLE_WALL, "Cobblestone Wall" }, { BLOCK_MOSSY_COBBLE_WALL, "Mossy Cobblestone Wall" }, { BLOCK_SILVER_STAINED_GLASS, "Light Gray Stained Glass" },
	{ BLOCK_WHITE_STAINED_PANE, "White Stained Glass Pane" }, { BLOCK_ORANGE_STAINED_PANE, "Orange Stained Glass Pane" }, { BLOCK_MAGENTA_STAINED_PANE, "Magenta Stained Glass Pane" },
	{ BLOCK_LIGHT_BLUE_STAINED_PANE, "Light Blue Stained Glass Pane" }, { BLOCK_YELLOW_STAINED_PANE, "Yellow Stained Glass Pane" }, { BLOCK_LIME_STAINED_PANE, "Lime Stained Glass Pane" },
	{ BLOCK_PINK_STAINED_PANE, "Pink Stained Glass Pane" }, { BLOCK_GRAY_STAINED_PANE, "Gray Stained Glass Pane" }, { BLOCK_SILVER_STAINED_PANE, "Light Gray Stained Glass Pane" },
	{ BLOCK_CYAN_STAINED_PANE, "Cyan Stained Glass Pane" }, { BLOCK_PURPLE_STAINED_PANE, "Purple Stained Glass Pane" }, { BLOCK_BLUE_STAINED_PANE, "Blue Stained Glass Pane" },
	{ BLOCK_BROWN_STAINED_PANE, "Brown Stained Glass Pane" }, { BLOCK_GREEN_STAINED_PANE, "Green Stained Glass Pane" }, { BLOCK_RED_STAINED_PANE, "Red Stained Glass Pane" },
	{ BLOCK_BLACK_STAINED_PANE, "Black Stained Glass Pane" }, { BLOCK_WHITE_CARPET, "Carpet" }, { BLOCK_SILVER_CARPET, "Light Gray Carpet" }, { BLOCK_JACK_O_LANTERN, "Jack o'Lantern" },
	{ BLOCK_SUNFLOWER_TOP, "Sunflower" }, { BLOCK_LILAC_TOP, "Lilac" }, { BLOCK_DOUBLE_TALLGRASS_TOP, "Double Tallgrass" }, { BLOCK_LARGE_FERN_TOP, "Large Fern" },
	{ BLOCK_ROSE_BUSH_TOP, "Rose Bush" }, { BLOCK_PEONY_TOP, "Peony" }, { BLOCK_REDSTONE_WIRE, "Redstone Dust" }, { BLOCK_REDSTONE_TORCH_ON, "Redstone Torch" },
	{ BLOCK_REDSTONE_TORCH_OFF, "Redstone Torch" }, { BLOCK_WOOD_BUTTON, "Button" }, { BLOCK_STONE_PLATE, "Pressure Plate" }, { BLOCK_WOOD_PLATE, "Pressure Plate" },
	{ BLOCK_GOLD_PLATE, "Weighted Pressure Plate (Light)" }, { BLOCK_IRON_PLATE, "Weighted Pressure Plate (Heavy)" }, { BLOCK_REPEATER_OFF, "Redstone Repeater" },
	{ BLOCK_REPEATER_ON, "Redstone Repeater" }, { BLOCK_COMPARATOR_OFF, "Redstone Comparator" }, { BLOCK_COMPARATOR_ON, "Redstone Comparator" }, { BLOCK_PISTON_BASE, "Piston" },
	{ BLOCK_STICKY_PISTON_BASE, "Sticky Piston" }, { BLOCK_SKULL_BLOCK_CREEPER, "Creeper Head" }, { BLOCK_SKULL_BLOCK_SKELETON, "Skeleton Skull" }, { BLOCK_SKULL_BLOCK_STEVE, "Head" },
	{ BLOCK_SKULL_BLOCK_WITHER, "Wither Skeleton Skull" }, { BLOCK_SKULL_BLOCK_ZOMBIE, "Zombie Head" }, { BLOCK_DOUBLE_STONE_SLAB, "Stone Slab" }, { BLOCK_END_PORTAL_FRAME, "End Portal" }, { BLOCK_NETHER_PORTAL, "Portal" },
};

void item_display_name(int id, char *out, int size)
{
	size_t i;
	int n = 0, start = 1;
	out[0] = 0;
	for (i = 0; i < sizeof game_names / sizeof game_names[0]; ++i)
		if (game_names[i].id == id) { snprintf(out, (size_t)size, "%s", game_names[i].name); return; }
	for (i = 0; i < sizeof names / sizeof names[0]; ++i) {
		const char *p = names[i].name;
		if (names[i].id != id) continue;
		if (*p == '@') ++p;
		for (; *p && n < size - 1; ++p) {
			char c = *p;
			if (c == '_') { out[n++] = ' '; start = 1; continue; }
			out[n++] = (c >= 'A' && c <= 'Z' && !start) ? (char)(c + 32) : c;
			start = 0;
		}
		out[n] = 0;
		return;
	}
}
