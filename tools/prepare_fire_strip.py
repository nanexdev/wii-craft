#!/usr/bin/env python3
"""Builds the fire strip: fire_layer_0 on the left and fire_layer_1 on the right, 32 frames of 16 by 16 each."""
import sys
from pathlib import Path
from PIL import Image

def main():
	if len(sys.argv) != 2:
		raise SystemExit("usage: prepare_fire_strip.py output.png")
	texture_dir = Path(__file__).resolve().parents[1] / "textures" / "blocks"
	strip = Image.new("RGBA", (32, 512))
	for layer in range(2):
		image = Image.open(texture_dir / ("fire_layer_%d.png" % layer)).convert("RGBA")
		if image.size != (16, 512):
			raise SystemExit("fire_layer_%d.png must be 16x512, got %s" % (layer, image.size))
		strip.paste(image, (layer * 16, 0))
	strip.save(sys.argv[1])

if __name__ == "__main__":
	main()
