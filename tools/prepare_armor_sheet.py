#!/usr/bin/env python3
"""Packs the worn armour layers into one sheet: leather, chainmail, iron, gold and diamond, layer 1 then layer 2, each 64x32,
then bare leather to be dyed and the leather overlays, both layers of each.

Usage: prepare_armor_sheet.py <output_png>
"""
import os
import sys

from PIL import Image, ImageChops

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "textures", "models", "armor")
LEATHER = (0xA0, 0x65, 0x40) # the colour of undyed leather


def load(name):
	return Image.open(os.path.join(ROOT, name)).convert("RGBA")


sheet = Image.new("RGBA", (64, 448), (0, 0, 0, 0))
for i, material in enumerate(("leather", "chainmail", "iron", "gold", "diamond")):
	for layer in (1, 2):
		art = load("%s_layer_%d.png" % (material, layer))
		if material == "leather":
			alpha = art.getchannel("A")
			art = ImageChops.multiply(art.convert("RGB"), Image.new("RGB", art.size, LEATHER)).convert("RGBA")
			art.putalpha(alpha)
			art.alpha_composite(load("leather_layer_%d_overlay.png" % layer))
		sheet.paste(art, (0, (i * 2 + layer - 1) * 32))
for layer in (1, 2):
	sheet.paste(load("leather_layer_%d.png" % layer), (0, (10 + layer - 1) * 32))
	sheet.paste(load("leather_layer_%d_overlay.png" % layer), (0, (12 + layer - 1) * 32))
sheet.save(sys.argv[1])
