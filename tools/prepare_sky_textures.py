#!/usr/bin/env python3
"""Packs the sun and the full moon into one 64x32 sprite sheet.

Layout: sun at x=0, full moon at x=32. Usage: prepare_sky_textures.py OUTPUT.png
"""

import sys
from pathlib import Path

from PIL import Image


SPRITE_SIZE = 32
ENVIRONMENT_DIR = Path(__file__).resolve().parents[1] / "textures" / "environment"


def load_sprite(name):
	image = Image.open(ENVIRONMENT_DIR / name).convert("RGBA")
	sprite = image.crop((0, 0, SPRITE_SIZE, SPRITE_SIZE))
	if sprite.size != (SPRITE_SIZE, SPRITE_SIZE):
		raise ValueError(f"{name} is too small for a {SPRITE_SIZE}x{SPRITE_SIZE} sprite")
	return sprite


def main():
	if len(sys.argv) != 2:
		print("usage: prepare_sky_textures.py OUTPUT.png", file=sys.stderr)
		return 2

	sheet = Image.new("RGBA", (SPRITE_SIZE * 2, SPRITE_SIZE), (0, 0, 0, 0))
	sheet.paste(load_sprite("sun.png"), (0, 0))
	sheet.paste(load_sprite("moon_phases.png"), (SPRITE_SIZE, 0))
	sheet.save(sys.argv[1])
	return 0


if __name__ == "__main__":
	sys.exit(main())
