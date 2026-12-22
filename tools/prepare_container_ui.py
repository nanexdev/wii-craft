#!/usr/bin/env python3
"""Packs the vanilla container screens into one 1024x512 sheet for the Wii build.

Usage: prepare_container_ui.py <output_png>

Quadrants (each a 256x256 vanilla texture, the panel is its top left 176x166): inventory at 0,0 (its effect icons are below the panel),
crafting table at 256,0, the empty armor slot icons at x 232, furnace at 0,256, chest (generic_54) at 256,256, enchanting table at 512,0, anvil at 768,0,
brewing stand at 512,256 and the 128x128 rune font of the enchanting table at 768,256. The top half of the horse screen is at 256,168 with its armour slot mark at 432,168 and its chest slots at 144,168. The C side (container.c, gui.c) must match.
"""
import os
import sys

from PIL import Image

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
SRC = (("inventory.png", 0, 0), ("crafting_table.png", 256, 0), ("furnace.png", 0, 256), ("generic_54.png", 256, 256),
	("enchanting_table.png", 512, 0), ("anvil.png", 768, 0), ("brewing_stand.png", 512, 256))

sheet = Image.new("RGBA", (1024, 512), (0, 0, 0, 0))
for name, x, y in SRC:
	sheet.paste(Image.open(os.path.join(ROOT, "textures", "gui", "container", name)).convert("RGBA"), (x, y))
# the empty armor slot icons, helmet first, in the free space right of the inventory panel
for i, part in enumerate(("helmet", "chestplate", "leggings", "boots")):
	sheet.paste(Image.open(os.path.join(ROOT, "textures", "items", "empty_armor_slot_%s.png" % part)).convert("RGBA"), (232, i * 16))
sheet.paste(Image.open(os.path.join(ROOT, "textures", "font", "ascii_sga.png")).convert("RGBA"), (768, 256))
horse = Image.open(os.path.join(ROOT, "textures", "gui", "container", "horse.png")).convert("RGBA")
sheet.paste(horse.crop((0, 0, 176, 83)), (256, 168))
sheet.paste(horse.crop((0, 220, 18, 238)), (432, 168))
sheet.paste(horse.crop((0, 166, 90, 220)), (144, 168)) # a donkey's chest slots
# the tops of the dispenser and hopper screens, over the free space under the rune font
for name, rows, y in (("dispenser.png", 83, 384), ("hopper.png", 44, 467)):
	sheet.paste(Image.open(os.path.join(ROOT, "textures", "gui", "container", name)).convert("RGBA").crop((0, 0, 176, rows)), (768, y))
# the villager's screen top, its arrow buttons and its crossed-out mark, below the furnace panel
villager = Image.open(os.path.join(ROOT, "textures", "gui", "container", "villager.png")).convert("RGBA")
sheet.paste(villager.crop((0, 0, 176, 84)), (0, 424))
sheet.paste(villager.crop((176, 0, 240, 38)), (176, 424))
sheet.paste(villager.crop((212, 0, 240, 21)) if villager.width > 212 else villager.crop((0, 0, 1, 1)), (176, 464))
sheet.save(sys.argv[1])
