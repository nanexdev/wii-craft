#!/usr/bin/env python3
"""Crops and blurs the vanilla menu art into the PNGs the Wii build converts to TPL.

Usage: prepare_menu_textures.py <output_dir>
"""
import os
import sys

from PIL import Image

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
GUI = os.path.join(ROOT, "textures", "gui")
PANORAMA_FACES = [os.path.join(GUI, "title", "background", "panorama_%d.png" % i) for i in range(6)]
FACE_SIZE = 256
LOGO_PART_W = 155
LOGO_PART_H = 44
LOGO_SHEET_W = 312


def save_logo(out_dir):
	# The source stacks "MINEC" (0, 0) over "RAFT" (0, 45). The title shows them as one row: MINEC, then RAFT.
	image = Image.open(os.path.join(GUI, "title", "minecraft.png")).convert("RGBA")
	logo = Image.new("RGBA", (LOGO_SHEET_W, LOGO_PART_H), (0, 0, 0, 0))
	logo.paste(image.crop((0, 0, LOGO_PART_W, LOGO_PART_H)), (0, 0))
	logo.paste(image.crop((0, 45, LOGO_PART_W, 45 + LOGO_PART_H)), (LOGO_PART_W, 0))
	logo.save(os.path.join(out_dir, "menu_logo.png"))


def save_widgets(out_dir):
	# Rows 46-146 of the widget sheet: button states at y 20 (normal) and 40 (hover), globes at y 60 and 80.
	image = Image.open(os.path.join(GUI, "widgets.png")).convert("RGBA")
	image.crop((0, 46, 200, 146)).save(os.path.join(out_dir, "menu_widgets.png"))


def save_panorama(out_dir):
	# Six faces in a 3x2 atlas: horizon faces 0-3 in a row, then top and bottom.
	atlas = Image.new("RGB", (FACE_SIZE * 3, FACE_SIZE * 2))
	for index, path in enumerate(PANORAMA_FACES):
		face = Image.open(path).convert("RGB").resize((FACE_SIZE, FACE_SIZE), Image.LANCZOS)
		atlas.paste(face, (FACE_SIZE * (index % 3), FACE_SIZE * (index // 3)))
	atlas.save(os.path.join(out_dir, "menu_panorama.png"))


def save_options(out_dir):
	# The dirt tile is tinted in game, so it is saved as plain RGB.
	image = Image.open(os.path.join(GUI, "options_background.png")).convert("RGB")
	image.save(os.path.join(out_dir, "menu_options.png"))


def save_controls(out_dir):
	# Controller photos scaled to multiples of 4 so the TPL blocks divide evenly; alpha is kept for RGB5A3.
	root = os.path.join(ROOT, "textures")
	photos = [
		("wii_nunchuck.png", "menu_controls_wii.png", (200, 200)),
		("GameCube_controller.png", "menu_controls_gc.png", (256, 200)),
	]
	for source, target, size in photos:
		image = Image.open(os.path.join(root, source)).convert("RGBA")
		image.resize(size, Image.LANCZOS).save(os.path.join(out_dir, target))


def main():
	if len(sys.argv) != 2:
		print("usage: prepare_menu_textures.py <output_dir>", file=sys.stderr)
		return 1
	out_dir = sys.argv[1]
	os.makedirs(out_dir, exist_ok=True)
	save_logo(out_dir)
	save_widgets(out_dir)
	save_panorama(out_dir)
	save_options(out_dir)
	save_controls(out_dir)
	return 0


if __name__ == "__main__":
	sys.exit(main())
