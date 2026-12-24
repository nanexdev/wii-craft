from pathlib import Path
import sys

from PIL import Image, ImageChops


TILE_SIZE = 16

# Each cell holds its tile TILE_REPEAT x TILE_REPEAT times (see TILE_REPEAT in source/common.h).
TILE_REPEAT = 2
# Cells across, TINT_TILE_COUNT in source/common.h.
TILE_COLUMNS = 32
TILE_CELL = TILE_SIZE * TILE_REPEAT


def load_image(texture_dir, name):
	return Image.open(texture_dir / name).convert("RGBA")


def grayscale(image):
	gray = image.convert("L")
	return Image.merge("RGBA", (gray, gray, gray, image.getchannel("A")))


def load_tile(texture_dir, name):
	image = load_image(texture_dir, name)
	if image.size != (TILE_SIZE, TILE_SIZE):
		raise ValueError(f"{name} must be {TILE_SIZE}x{TILE_SIZE}, got {image.size}")
	return grayscale(image)


def repeat_tile(tile):
	cell = Image.new("RGBA", (TILE_CELL, TILE_CELL))
	for y in range(TILE_REPEAT):
		for x in range(TILE_REPEAT):
			cell.paste(tile, (x * TILE_SIZE, y * TILE_SIZE))
	return cell


def main():
	if len(sys.argv) != 2:
		raise SystemExit("usage: prepare_tint_textures.py output_dir")
	output_dir = Path(sys.argv[1])
	texture_dir = Path(__file__).resolve().parents[1] / "textures" / "blocks"

	# Order must match GRASS_TOP_TILE, GRASS_OVERLAY_TILE, TALL_GRASS_TILE, FERN_TINT_TILE, the leaf tint tiles, VINE_TINT_TILE, LILY_PAD_TINT_TILE, GLASS_TINT_TILE the DOUBLE_ tint tiles and SPAWNER_TINT_TILE in source/common.h.
	tint_tiles = (
		load_tile(texture_dir, "grass_top.png"),
		load_tile(texture_dir, "grass_side_overlay.png"),
		load_tile(texture_dir, "tallgrass.png"),
		load_tile(texture_dir, "fern.png"),
		load_tile(texture_dir, "leaves_oak_opaque.png"),
		load_tile(texture_dir, "leaves_jungle_opaque.png"),
		load_tile(texture_dir, "leaves_acacia_opaque.png"),
		load_tile(texture_dir, "leaves_big_oak_opaque.png"),
		load_tile(texture_dir, "vine.png"),
		ImageChops.multiply(load_tile(texture_dir, "waterlily.png"), Image.new("RGBA", (TILE_SIZE, TILE_SIZE), (0x20, 0x80, 0x30, 255))), # BlockLilyPad has one colour in every biome
		load_tile(texture_dir, "glass.png"),
		load_tile(texture_dir, "double_plant_grass_bottom.png"),
		load_tile(texture_dir, "double_plant_grass_top.png"),
		load_tile(texture_dir, "double_plant_fern_bottom.png"),
		load_tile(texture_dir, "double_plant_fern_top.png"),
		load_image(texture_dir, "mob_spawner.png"), # in colour: the spawner is alpha tested here like glass, under a white tint
		load_image(texture_dir, "reeds.png"), # in colour as well: BlockReed lays the grass tint over it
	)
	grass = Image.new("RGBA", (TILE_CELL * TILE_COLUMNS, TILE_CELL))
	for tile_index, tile in enumerate(tint_tiles):
		grass.paste(repeat_tile(tile), (tile_index * TILE_CELL, 0))
	grass.save(output_dir / "grass_tint.png")

	water = load_image(texture_dir, "water_still.png")
	if water.width != TILE_SIZE or water.height % TILE_SIZE:
		raise ValueError(f"water_still.png must be {TILE_SIZE} wide with whole frames, got {water.size}")
	grayscale(water).save(output_dir / "water_strip.png")

	lava = load_image(texture_dir, "lava_still.png")
	if lava.height % lava.width:
		raise ValueError(f"lava_still.png must hold whole square frames, got {lava.size}")
	lava.save(output_dir / "lava_strip.png")


if __name__ == "__main__":
	main()
