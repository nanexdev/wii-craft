#!/usr/bin/env python3
"""Crops a 64x64 region of clouds.png and mirrors it into a seamless 128x128 tile.

Usage: prepare_cloud_texture.py OUTPUT.png
"""

import sys
from pathlib import Path

from PIL import Image, ImageOps


CROP_SIZE = 64
CROP_ORIGIN = (40, 52)
ENVIRONMENT_DIR = Path(__file__).resolve().parents[1] / "textures" / "environment"


def main():
	if len(sys.argv) != 2:
		print("usage: prepare_cloud_texture.py OUTPUT.png", file=sys.stderr)
		return 2

	source = Image.open(ENVIRONMENT_DIR / "clouds.png").convert("RGBA")
	x, y = CROP_ORIGIN
	crop = source.crop((x, y, x + CROP_SIZE, y + CROP_SIZE))
	tile = Image.new("RGBA", (CROP_SIZE * 2, CROP_SIZE * 2))
	tile.paste(crop, (0, 0))
	tile.paste(ImageOps.mirror(crop), (CROP_SIZE, 0))
	tile.paste(ImageOps.flip(crop), (0, CROP_SIZE))
	tile.paste(ImageOps.flip(ImageOps.mirror(crop)), (CROP_SIZE, CROP_SIZE))
	tile.save(sys.argv[1])
	return 0


if __name__ == "__main__":
	sys.exit(main())
