#!/usr/bin/env python3
"""Generate missing 1.7.10 spawn-egg icons from the vanilla egg masks."""
from pathlib import Path

from PIL import Image, ImageChops


ROOT = Path(__file__).resolve().parent.parent
TEXTURE_DIR = ROOT / "textures" / "items"

# Primary and secondary colors from the 1.7.10 EntityList egg registrations.
EGGS = {
	"spawn_egg_pig.png": (0xF0A5A2, 0xDB635F),
	"spawn_egg_cow.png": (0x443626, 0xA1A1A1),
	"spawn_egg_chicken.png": (0xA1A1A1, 0xFF0000),
	"spawn_egg_sheep.png": (0xE7E7E7, 0xFFB5B5),
	"spawn_egg_creeper.png": (0x0DA70B, 0x000000),
	"spawn_egg_skeleton.png": (0xC1C1C1, 0x494949),
	"spawn_egg_spider.png": (0x342D27, 0xA80E0E),
	"spawn_egg_zombie.png": (0x00AFAF, 0x799C65),
	"spawn_egg_wolf.png": (0xD7D3D3, 0xCEAF96),
	"spawn_egg_ocelot.png": (15720061, 5653556),
	"spawn_egg_enderman.png": (0x161616, 0x000000),
	"spawn_egg_cave_spider.png": (803406, 11013646),
	"spawn_egg_silverfish.png": (0x6E6E6E, 0x303030),
	"spawn_egg_zombie_pigman.png": (15373203, 5009705),
	"spawn_egg_squid.png": (2243405, 7375001),
	"spawn_egg_mooshroom.png": (10489616, 12040119),
	"spawn_egg_bat.png": (4996656, 986895),
	"spawn_egg_slime.png": (5349438, 8306542),
	"spawn_egg_magma_cube.png": (3407872, 16579584),
	"spawn_egg_ghast.png": (16382457, 12369084),
	"spawn_egg_blaze.png": (16167425, 16775294),
	"spawn_egg_villager.png": (5651507, 12422002),
	"spawn_egg_horse.png": (12623485, 15656192),
	"spawn_egg_witch.png": (3407872, 5349438),
	"spawn_egg_giant.png": (44975, 7969893),
	"spawn_egg_wither.png": (1315860, 5075616),
	"spawn_egg_ender_dragon.png": (1447446, 10675115),
	"spawn_egg_ender_crystal.png": (16733695, 8388736),
	"spawn_egg_wither_skeleton.png": (1315860, 4672845),
	# no 1.7.10 eggs: the colours of bone and of a zombie over the horse egg's spots
	"spawn_egg_skeleton_horse.png": (0xC1C1C1, 0xEEE500),
	"spawn_egg_zombie_horse.png": (0x315234, 0x97C284),
}


def tint_mask(mask, color):
	gray = mask.convert("L")
	channels = [gray.point(lambda value: value * ((color >> shift) & 0xFF) // 255) for shift in (16, 8, 0)]
	return Image.merge("RGBA", (*channels, mask.getchannel("A")))


def main():
	base = Image.open(TEXTURE_DIR / "spawn_egg.png").convert("RGBA")
	overlay = Image.open(TEXTURE_DIR / "spawn_egg_overlay.png").convert("RGBA")
	if base.size != (16, 16) or overlay.size != (16, 16):
		raise ValueError("spawn egg masks must be 16x16")
	for filename, (primary, secondary) in EGGS.items():
		image = Image.alpha_composite(tint_mask(base, primary), tint_mask(overlay, secondary))
		image.save(TEXTURE_DIR / filename)


if __name__ == "__main__":
	main()