#!/usr/bin/env python3
"""Packs the legacy4J creative and inventory sprites into one RGBA sheet for the Wii build.

Usage: prepare_legacy_ui.py <output_png>

Sheet layout (texel coordinates, x y w h). The C side (gui.c, LEGACY_UI_* constants) must match:
  panel          0   0 418 294   creative panel, drawn at half scale (209 x 147 GUI units)
  tab            0 294  54  56   selected creative tab, drawn at half scale (27 x 28 GUI units)
  slot         54 294  18  18   empty inventory slot, drawn 1:1
  slot_highlight 72 294  18  18   cursor highlight, drawn 1:1
  hotbar_select 90 294  24  24   hotbar selection frame, drawn 1:1
"""
import os
import sys

from PIL import Image

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
SPRITES = os.path.join(ROOT, "textures", "legacy4Jmod", "legacy", "textures", "gui", "sprites")

SHEET_W = 420
SHEET_H = 352

PARTS = [
        ("creative/creative_panel_8_small.png", 0, 0),
        ("creative/tab_creative8_small_m.png", 0, 294),
        ("container/button_slot.png", 54, 294),
        ("container/slot_highlight.png", 72, 294),
        ("hud/hotbar_selection.png", 90, 294),
]


def main():
        if len(sys.argv) != 2:
                sys.exit("usage: prepare_legacy_ui.py <output_png>")
        sheet = Image.new("RGBA", (SHEET_W, SHEET_H), (0, 0, 0, 0))
        for name, x, y in PARTS:
                image = Image.open(os.path.join(SPRITES, name)).convert("RGBA")
                sheet.paste(image, (x, y))
        sheet.save(sys.argv[1])


if __name__ == "__main__":
        main()
