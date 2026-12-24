#!/usr/bin/env python3
"""Checks portal.png, the 32 frames of 16 by 16 of the Nether portal, and writes it as the strip the game animates."""
import sys
from pathlib import Path
from PIL import Image

def main():
	if len(sys.argv) != 2:
		raise SystemExit("usage: prepare_portal_strip.py output.png")
	image = Image.open(Path(__file__).resolve().parents[1] / "textures" / "blocks" / "portal.png").convert("RGBA")
	if image.size != (16, 512):
		raise SystemExit("portal.png must be 16x512, got %s" % (image.size,))
	image.save(sys.argv[1])

if __name__ == "__main__":
	main()
