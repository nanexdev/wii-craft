from pathlib import Path
import sys

from PIL import Image, ImageChops


TILE_SIZE = 16

# Leaves are baked to their final colour, so they draw in the opaque layer without tinting.
LEAF_FOLIAGE = (145, 189, 89)
LEAF_BIRCH = (128, 167, 85)
LEAF_SPRUCE = (97, 153, 97)


def load_tile(texture_dir, name, tint=None):
	image = Image.open(texture_dir / name).convert("RGBA")
	if image.size[0] == TILE_SIZE and image.size[1] > TILE_SIZE and image.size[1] % TILE_SIZE == 0:
		image = image.crop((0, 0, TILE_SIZE, TILE_SIZE)) # animated strip: the first frame
	if image.size != (TILE_SIZE, TILE_SIZE):
		raise ValueError(f"{name} must be {TILE_SIZE}x{TILE_SIZE}, got {image.size}")
	if tint is None:
		return image
	gray = image.convert("L")
	gray_rgba = Image.merge("RGBA", (gray, gray, gray, image.getchannel("A")))
	return ImageChops.multiply(gray_rgba, Image.new("RGBA", image.size, tint + (255,)))


# (file, tint) pairs. Order must match the *_TILE defines in source/common.h.
TILE_SOURCES = (
	("dirt.png", None),                      # DIRT_TILE
	("stone.png", None),                     # STONE_TILE
	("sand.png", None),                      # SAND_TILE
	("coal_ore.png", None),                  # COAL_ORE_TILE
	("iron_ore.png", None),                  # IRON_ORE_TILE
	("gold_ore.png", None),                  # GOLD_ORE_TILE
	("diamond_ore.png", None),               # DIAMOND_ORE_TILE
	("redstone_ore.png", None),              # REDSTONE_ORE_TILE
	("lapis_ore.png", None),                 # LAPIS_ORE_TILE
	("log_oak.png", None),                   # LOG_SIDE_TILE
	("log_oak_top.png", None),               # LOG_TOP_TILE
	("flower_rose.png", None),               # ROSE_TILE (alpha tested)
	("flower_dandelion.png", None),          # DANDELION_TILE (alpha tested)
	("snow.png", None),                      # SNOW_TILE
	("bedrock.png", None),                   # BEDROCK_TILE
	("gravel.png", None),                    # GRAVEL_TILE
	("clay.png", None),                      # CLAY_TILE
	("sandstone_top.png", None),             # SANDSTONE_TOP_TILE
	("sandstone_normal.png", None),          # SANDSTONE_SIDE_TILE
	("sandstone_bottom.png", None),          # SANDSTONE_BOTTOM_TILE
	("red_sand.png", None),                  # RED_SAND_TILE
	("cactus_top.png", None),                # CACTUS_TOP_TILE
	("cactus_side.png", None),               # CACTUS_SIDE_TILE
	("cactus_bottom.png", None),             # CACTUS_BOTTOM_TILE
	("pumpkin_top.png", None),               # PUMPKIN_TOP_TILE
	("pumpkin_side.png", None),              # PUMPKIN_SIDE_TILE
	("melon_top.png", None),                 # MELON_TOP_TILE
	("melon_side.png", None),                # MELON_SIDE_TILE
	("ice.png", None),                       # ICE_TILE
	("ice_packed.png", None),                # PACKED_ICE_TILE
	("grass_side_snowed.png", None),         # GRASS_SIDE_SNOWED_TILE
	("mycelium_top.png", None),              # MYCELIUM_TOP_TILE
	("mycelium_side.png", None),             # MYCELIUM_SIDE_TILE
	("dirt_podzol_top.png", None),           # PODZOL_TOP_TILE
	("dirt_podzol_side.png", None),          # PODZOL_SIDE_TILE
	("cobblestone.png", None),               # COBBLESTONE_TILE
	("hardened_clay.png", None),             # TERRACOTTA_TILE
	("log_birch.png", None),                 # BIRCH_LOG_SIDE_TILE
	("log_birch_top.png", None),             # BIRCH_LOG_TOP_TILE
	("log_spruce.png", None),                # SPRUCE_LOG_SIDE_TILE
	("log_spruce_top.png", None),           # SPRUCE_LOG_TOP_TILE
	("log_jungle.png", None),                # JUNGLE_LOG_SIDE_TILE
	("log_jungle_top.png", None),           # JUNGLE_LOG_TOP_TILE
	("log_acacia.png", None),                # ACACIA_LOG_SIDE_TILE
	("log_acacia_top.png", None),           # ACACIA_LOG_TOP_TILE
	("log_big_oak.png", None),               # DARK_OAK_LOG_SIDE_TILE
	("log_big_oak_top.png", None),          # DARK_OAK_LOG_TOP_TILE
	("leaves_oak_opaque.png", LEAF_FOLIAGE),        # OAK_LEAVES_TILE
	("leaves_birch_opaque.png", LEAF_BIRCH),        # BIRCH_LEAVES_TILE
	("leaves_spruce_opaque.png", LEAF_SPRUCE),      # SPRUCE_LEAVES_TILE
	("leaves_jungle_opaque.png", LEAF_FOLIAGE),     # JUNGLE_LEAVES_TILE
	("leaves_acacia_opaque.png", LEAF_FOLIAGE),     # ACACIA_LEAVES_TILE
	("leaves_big_oak_opaque.png", LEAF_FOLIAGE),    # DARK_OAK_LEAVES_TILE
	("deadbush.png", None),                  # DEAD_BUSH_TILE (alpha tested)
	("mushroom_red.png", None),             # RED_MUSHROOM_TILE (alpha tested)
	("mushroom_brown.png", None),           # BROWN_MUSHROOM_TILE (alpha tested)
	("reeds.png", None),                     # SUGAR_CANE_TILE (alpha tested)
	("torch_on.png", None),                 # TORCH_TILE (alpha tested)
	("ladder.png", None),                   # LADDER_TILE (alpha tested)
	("sponge.png", None),                   # SPONGE_TILE
	("lapis_block.png", None),              # LAPIS_BLOCK_TILE
	("sandstone_smooth.png", None),         # SANDSTONE_SMOOTH_TILE
	("sandstone_carved.png", None),         # SANDSTONE_CARVED_TILE
	("gold_block.png", None),               # GOLD_BLOCK_TILE
	("iron_block.png", None),               # IRON_BLOCK_TILE
	("brick.png", None),                    # BRICK_TILE
	("tnt_top.png", None),                  # TNT_TOP_TILE
	("tnt_side.png", None),                 # TNT_SIDE_TILE
	("tnt_bottom.png", None),               # TNT_BOTTOM_TILE
	("bookshelf.png", None),                # BOOKSHELF_TILE
	("planks_oak.png", None),               # PLANKS_OAK_TILE
	("cobblestone_mossy.png", None),        # MOSSY_COBBLESTONE_TILE
	("obsidian.png", None),                 # OBSIDIAN_TILE
	("mob_spawner.png", None),              # SPAWNER_TILE
	("jukebox_top.png", None),              # JUKEBOX_TOP_TILE
	("jukebox_side.png", None),             # JUKEBOX_SIDE_TILE
	("netherrack.png", None),               # NETHERRACK_TILE
	("soul_sand.png", None),                # SOUL_SAND_TILE
	("glowstone.png", None),                # GLOWSTONE_TILE
	("nether_brick.png", None),             # NETHER_BRICK_TILE
	("end_stone.png", None),                # END_STONE_TILE
	("redstone_lamp_off.png", None),        # REDSTONE_LAMP_OFF_TILE
	("redstone_lamp_on.png", None),         # REDSTONE_LAMP_ON_TILE
	("emerald_ore.png", None),              # EMERALD_ORE_TILE
	("emerald_block.png", None),            # EMERALD_BLOCK_TILE
	("redstone_block.png", None),           # REDSTONE_BLOCK_TILE
	("quartz_block_top.png", None),         # QUARTZ_TOP_TILE
	("quartz_block_side.png", None),        # QUARTZ_SIDE_TILE
	("quartz_block_bottom.png", None),      # QUARTZ_BOTTOM_TILE
	("quartz_ore.png", None),               # QUARTZ_ORE_TILE
	("coal_block.png", None),               # COAL_BLOCK_TILE
	("diamond_block.png", None),            # DIAMOND_BLOCK_TILE
	("hay_block_top.png", None),            # HAY_TOP_TILE
	("hay_block_side.png", None),           # HAY_SIDE_TILE
	("noteblock.png", None),                # NOTEBLOCK_TILE
	("stonebrick.png", None),               # STONEBRICK_TILE
	("stonebrick_mossy.png", None),         # STONEBRICK_MOSSY_TILE
	("stonebrick_cracked.png", None),       # STONEBRICK_CRACKED_TILE
	("stonebrick_carved.png", None),        # STONEBRICK_CARVED_TILE
	("wool_colored_white.png", None),       # WOOL_WHITE_TILE
	("wool_colored_orange.png", None),      # WOOL_ORANGE_TILE
	("wool_colored_magenta.png", None),     # WOOL_MAGENTA_TILE
	("wool_colored_light_blue.png", None),  # WOOL_LIGHT_BLUE_TILE
	("wool_colored_yellow.png", None),      # WOOL_YELLOW_TILE
	("wool_colored_lime.png", None),        # WOOL_LIME_TILE
	("wool_colored_pink.png", None),        # WOOL_PINK_TILE
	("wool_colored_gray.png", None),        # WOOL_GRAY_TILE
	("wool_colored_silver.png", None),      # WOOL_SILVER_TILE
	("wool_colored_cyan.png", None),        # WOOL_CYAN_TILE
	("wool_colored_purple.png", None),      # WOOL_PURPLE_TILE
	("wool_colored_blue.png", None),        # WOOL_BLUE_TILE
	("wool_colored_brown.png", None),       # WOOL_BROWN_TILE
	("wool_colored_green.png", None),       # WOOL_GREEN_TILE
	("wool_colored_red.png", None),         # WOOL_RED_TILE
	("wool_colored_black.png", None),       # WOOL_BLACK_TILE
	("hardened_clay_stained_white.png", None),       # STAINED_CLAY_WHITE_TILE
	("hardened_clay_stained_orange.png", None),      # STAINED_CLAY_ORANGE_TILE
	("hardened_clay_stained_magenta.png", None),     # STAINED_CLAY_MAGENTA_TILE
	("hardened_clay_stained_light_blue.png", None),  # STAINED_CLAY_LIGHT_BLUE_TILE
	("hardened_clay_stained_yellow.png", None),      # STAINED_CLAY_YELLOW_TILE
	("hardened_clay_stained_lime.png", None),        # STAINED_CLAY_LIME_TILE
	("hardened_clay_stained_pink.png", None),        # STAINED_CLAY_PINK_TILE
	("hardened_clay_stained_gray.png", None),        # STAINED_CLAY_GRAY_TILE
	("hardened_clay_stained_silver.png", None),      # STAINED_CLAY_SILVER_TILE
	("hardened_clay_stained_cyan.png", None),        # STAINED_CLAY_CYAN_TILE
	("hardened_clay_stained_purple.png", None),      # STAINED_CLAY_PURPLE_TILE
	("hardened_clay_stained_blue.png", None),        # STAINED_CLAY_BLUE_TILE
	("hardened_clay_stained_brown.png", None),       # STAINED_CLAY_BROWN_TILE
	("hardened_clay_stained_green.png", None),       # STAINED_CLAY_GREEN_TILE
	("hardened_clay_stained_red.png", None),         # STAINED_CLAY_RED_TILE
	("hardened_clay_stained_black.png", None),       # STAINED_CLAY_BLACK_TILE
	("planks_spruce.png", None),            # PLANKS_SPRUCE_TILE
	("planks_birch.png", None),             # PLANKS_BIRCH_TILE
	("planks_jungle.png", None),            # PLANKS_JUNGLE_TILE
	("planks_acacia.png", None),            # PLANKS_ACACIA_TILE
	("planks_big_oak.png", None),           # PLANKS_DARK_OAK_TILE
	("sapling_oak.png", None),              # SAPLING_OAK_TILE (alpha tested)
	("sapling_spruce.png", None),           # SAPLING_SPRUCE_TILE (alpha tested)
	("sapling_birch.png", None),            # SAPLING_BIRCH_TILE (alpha tested)
	("sapling_jungle.png", None),           # SAPLING_JUNGLE_TILE (alpha tested)
	("sapling_roofed_oak.png", None),       # SAPLING_DARK_OAK_TILE (alpha tested)
	("flower_blue_orchid.png", None),       # FLOWER_BLUE_ORCHID_TILE (alpha tested)
	("flower_allium.png", None),            # FLOWER_ALLIUM_TILE (alpha tested)
	("flower_houstonia.png", None),         # FLOWER_HOUSTONIA_TILE (alpha tested)
	("flower_tulip_red.png", None),         # FLOWER_TULIP_RED_TILE (alpha tested)
	("flower_tulip_orange.png", None),      # FLOWER_TULIP_ORANGE_TILE (alpha tested)
	("flower_tulip_white.png", None),       # FLOWER_TULIP_WHITE_TILE (alpha tested)
	("flower_tulip_pink.png", None),        # FLOWER_TULIP_PINK_TILE (alpha tested)
	("flower_oxeye_daisy.png", None),       # FLOWER_OXEYE_DAISY_TILE (alpha tested)
	("anvil_base.png", None),               # ANVIL_BASE_TILE
	("anvil_top_damaged_0.png", None),      # ANVIL_TOP_TILE
	("stone_slab_top.png", None),           # STONE_SLAB_TOP_TILE
	("stone_slab_side.png", None),          # STONE_SLAB_SIDE_TILE
	("door_wood_lower.png", None),          # DOOR_WOOD_LOWER_TILE
	("door_wood_upper.png", None),          # DOOR_WOOD_UPPER_TILE
	("mushroom_block_skin_brown.png", None), # MUSHROOM_BLOCK_SKIN_BROWN_TILE
	("mushroom_block_skin_red.png", None),   # MUSHROOM_BLOCK_SKIN_RED_TILE
	("mushroom_block_inside.png", None),     # MUSHROOM_BLOCK_INSIDE_TILE
	("mushroom_block_skin_stem.png", None),  # MUSHROOM_BLOCK_STEM_TILE
	("fire_layer_0.png", None),                # FIRE_TILE (alpha tested, first frame)
	("crafting_table_top.png", None),
	("crafting_table_side.png", None),
	("crafting_table_front.png", None),
	("furnace_top.png", None),
	("furnace_side.png", None),
	("furnace_front_off.png", None),
	("furnace_front_on.png", None),
	("farmland_dry.png", None),
	("farmland_wet.png", None),
	("wheat_stage_0.png", None),
	("wheat_stage_1.png", None),
	("wheat_stage_2.png", None),
	("wheat_stage_3.png", None),
	("wheat_stage_4.png", None),
	("wheat_stage_5.png", None),
	("wheat_stage_6.png", None),
	("wheat_stage_7.png", None),
	("carrots_stage_0.png", None),
	("carrots_stage_1.png", None),
	("carrots_stage_2.png", None),
	("carrots_stage_3.png", None),
	("potatoes_stage_0.png", None),
	("potatoes_stage_1.png", None),
	("potatoes_stage_2.png", None),
	("potatoes_stage_3.png", None),
	("chest_top.png", None),
	("chest_side.png", None),
	("chest_front.png", None),
	("bed_feet_top.png", None),
	("bed_head_top.png", None),
	("bed_feet_top_pz.png", None),
	("bed_feet_top_nz.png", None),
	("bed_head_top_pz.png", None),
	("bed_head_top_nz.png", None),
	("bed_feet_side.png", None),
	("bed_head_side.png", None),
	("bed_feet_end.png", None),
	("bed_head_end.png", None),
	("bed_empty.png", None),
	("chest_inner.png", None),
	("chest_latch.png", None),
	("chest_back.png", None),
	("chest_bottom.png", None),
	("chest_lid_inner.png", None),
)

# Grid of TILE_COLUMNS x TILE_ROWS (see source/common.h). Tile n is at column n % columns, row n // columns.
TILE_COLUMNS = 16
TILE_ROWS = 16

# Each cell holds its tile TILE_REPEAT x TILE_REPEAT times (see TILE_REPEAT in source/common.h).
TILE_REPEAT = 4
TILE_CELL = TILE_SIZE * TILE_REPEAT


def repeat_tile(tile):
	cell = Image.new("RGBA", (TILE_CELL, TILE_CELL))
	for y in range(TILE_REPEAT):
		for x in range(TILE_REPEAT):
			cell.paste(tile, (x * TILE_SIZE, y * TILE_SIZE))
	return cell


def main():
	if len(sys.argv) != 2:
		raise SystemExit("usage: prepare_block_atlas.py output.png")
	texture_dir = Path(__file__).resolve().parents[1] / "textures" / "blocks"
	tiles = [load_tile(texture_dir, name, tint) for name, tint in TILE_SOURCES]
	# Stems, as renderBlockStem: a stage shows the top (age * 2 + 2) rows of the texture standing on the ground, green turning yellow with age.
	for name in ("pumpkin_stem_disconnected.png", "melon_stem_disconnected.png"):
		source = Image.open(texture_dir / name).convert("RGBA")
		for age in range(8):
			height = age * 2 + 2
			tile = Image.new("RGBA", (TILE_SIZE, TILE_SIZE))
			tile.paste(source.crop((0, 0, TILE_SIZE, height)), (0, TILE_SIZE - height))
			tint = (age * 32, 255 - age * 8, age * 4)
			bands = tile.split()
			tile = Image.merge("RGBA", [band.point(lambda v, m=m: v * m // 255) for band, m in zip(bands[:3], tint)] + [bands[3]])
			tiles.append(tile)
	# Tiles 220 and up, after the stems, in the order of their _TILE numbers in source/common.h. The nether wart is three stages from tile 230.
	for name in ("glass.png", "glass_pane_top.png", "trapdoor.png", "door_iron_lower.png", "door_iron_upper.png", "enchanting_table_top.png", "enchanting_table_side.png", "enchanting_table_bottom.png",
			"brewing_stand_base.png", "brewing_stand.png", "nether_wart_stage_0.png", "nether_wart_stage_1.png", "nether_wart_stage_2.png",
			"anvil_top_damaged_1.png", "anvil_top_damaged_2.png"):
		tiles.append(load_tile(texture_dir, name))
	if len(tiles) > TILE_COLUMNS * TILE_ROWS:
		raise SystemExit(f"{len(tiles)} tiles do not fit a {TILE_COLUMNS}x{TILE_ROWS} grid")

	atlas = Image.new("RGBA", (TILE_CELL * TILE_COLUMNS, TILE_CELL * TILE_ROWS))
	for tile_index, tile in enumerate(tiles):
		atlas.paste(repeat_tile(tile), ((tile_index % TILE_COLUMNS) * TILE_CELL, (tile_index // TILE_COLUMNS) * TILE_CELL))
	atlas.save(sys.argv[1])


if __name__ == "__main__":
	main()