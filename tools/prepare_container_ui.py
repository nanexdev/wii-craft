#!/usr/bin/env python3
"""Packs the vanilla container screens into one 512x512 sheet for the Wii build.

Usage: prepare_container_ui.py <output_png>

Quadrants (each a 256x256 vanilla texture, the panel is its top left 176x166): inventory at 0,0 (its effect icons are below the panel),
crafting table at 256,0, the empty armor slot icons at x 232, furnace at 0,256, chest (generic_54) at 256,256. The C side (container.c, gui.c) must match.
"""
import os
import sys

from PIL import Image

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
SRC = (("inventory.png", 0, 0), ("crafting_table.png", 256, 0), ("furnace.png", 0, 256), ("generic_54.png", 256, 256))

sheet = Image.new("RGBA", (512, 512), (0, 0, 0, 0))
for name, x, y in SRC:
	sheet.paste(Image.open(os.path.join(ROOT, "textures", "gui", "container", name)).convert("RGBA"), (x, y))
# the empty armor slot icons, helmet first, in the free space right of the inventory panel
for i, part in enumerate(("helmet", "chestplate", "leggings", "boots")):
	sheet.paste(Image.open(os.path.join(ROOT, "textures", "items", "empty_armor_slot_%s.png" % part)).convert("RGBA"), (232, i * 16))
sheet.save(sys.argv[1])
