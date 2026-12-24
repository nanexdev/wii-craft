#!/usr/bin/env python3
"""Packs the creative inventory's tabs, its list panel, its inventory panel and the search field of the list panel into one 256x416 sheet.

Usage: prepare_creative_ui.py <creative_inventory folder> <output_png>
"""
import os
import sys

from PIL import Image

# file, box cut from it, place on the sheet
PARTS = [
	("tabs.png", (0, 0, 256, 128), (0, 0)),
	("tab_items.png", (0, 0, 195, 136), (0, 128)),
	("tab_inventory.png", (0, 0, 195, 136), (0, 264)),
	("tab_item_search.png", (80, 4, 170, 16), (0, 400)),
]


def main():
	if len(sys.argv) != 3:
		sys.exit("usage: prepare_creative_ui.py <creative_inventory folder> <output_png>")
	sheet = Image.new("RGBA", (256, 416), (0, 0, 0, 0))
	for name, box, place in PARTS:
		sheet.paste(Image.open(os.path.join(sys.argv[1], name)).convert("RGBA").crop(box), place)
	sheet.save(sys.argv[2])


if __name__ == "__main__":
	main()
