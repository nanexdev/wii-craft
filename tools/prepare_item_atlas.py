#!/usr/bin/env python3
"""Pack the non-block item textures into one 16x16-tile atlas.

Reads the entries of source/item_list.h in order, so tile i holds item ITEM_FIRST + i.
A texture named "file.png:N" is frame N of an animated strip (clock, compass); without the number the first is used.
Usage: prepare_item_atlas.py OUTPUT.png
"""
import re
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
ITEM_LIST = ROOT / "source" / "item_list.h"
TEXTURE_DIR = ROOT / "textures" / "items"

TILE_SIZE = 16
COLUMNS = 16
ROWS = 32
MAX_ITEMS = COLUMNS * ROWS

ENTRY = re.compile(r'ITEM_ENTRY\((\w+),.*?\.texture = "([^"]+)"')


def read_texture_names():
    names = []
    for line in ITEM_LIST.read_text().splitlines():
        match = ENTRY.search(line)
        if match:
            names.append(match.group(2))
    return names


def load_tile(name):
    name, _, frame = name.partition(":")
    top = int(frame or 0) * TILE_SIZE
    image = Image.open(TEXTURE_DIR / name).convert("RGBA")
    if image.width != TILE_SIZE:
        raise SystemExit(f"{name}: expected width {TILE_SIZE}, got {image.width}")
    return image.crop((0, top, TILE_SIZE, top + TILE_SIZE))


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: prepare_item_atlas.py OUTPUT.png")

    names = read_texture_names()
    if len(names) > MAX_ITEMS:
        raise SystemExit(f"{len(names)} items do not fit in {MAX_ITEMS} tiles")

    atlas = Image.new("RGBA", (COLUMNS * TILE_SIZE, ROWS * TILE_SIZE), (0, 0, 0, 0))
    for index, name in enumerate(names):
        x = (index % COLUMNS) * TILE_SIZE
        y = (index // COLUMNS) * TILE_SIZE
        atlas.paste(load_tile(name), (x, y))

    # the last tiles, as common.h numbers them: three blocks whose item has a picture of its own, the leather overlays, a firework star's burst and a potion's liquid
    extra = ["reeds.png", "hopper.png", "brewing_stand.png", "leather_helmet_overlay.png", "leather_chestplate_overlay.png", "leather_leggings_overlay.png",
             "leather_boots_overlay.png", "fireworks_charge_overlay.png", "potion_overlay.png"]
    if len(names) > MAX_ITEMS - len(extra):
        raise SystemExit("no tiles left for the overlays")
    for index, name in enumerate(extra, MAX_ITEMS - len(extra)):
        atlas.paste(load_tile(name), ((index % COLUMNS) * TILE_SIZE, (index // COLUMNS) * TILE_SIZE))

    atlas.save(sys.argv[1])
    print(f"item atlas: {len(names)} tiles")


if __name__ == "__main__":
    main()
