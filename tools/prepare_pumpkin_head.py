#!/usr/bin/env python3
"""Lay the carved pumpkin out as a 16 pixel model box on a 64x64 sheet for the snow golem."""
import sys
from pathlib import Path

from PIL import Image


def main():
	if len(sys.argv) not in (2, 3):
		raise SystemExit("usage: prepare_pumpkin_head.py output.png [on]")
	lit = "on" if len(sys.argv) == 3 else "off"
	blocks = Path(__file__).resolve().parents[1] / "textures" / "blocks"
	top = Image.open(blocks / "pumpkin_top.png").convert("RGBA")
	side = Image.open(blocks / "pumpkin_side.png").convert("RGBA")
	face = Image.open(blocks / f"pumpkin_face_{lit}.png").convert("RGBA")
	sheet = Image.new("RGBA", (64, 64), (0, 0, 0, 0))
	# ModelBox layout for a 16x16x16 box at 0,0: top, bottom, then right, front, left, back below them.
	sheet.paste(top, (16, 0))
	sheet.paste(top, (32, 0))
	sheet.paste(side, (0, 16))
	sheet.paste(face, (16, 16))
	sheet.paste(side, (32, 16))
	sheet.paste(side, (48, 16))
	sheet.save(sys.argv[1])


if __name__ == "__main__":
	main()
