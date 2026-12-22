#!/usr/bin/env python3
"""The paintings sheet with the item frame's picture put in a free tile at (128, 64).

Usage: prepare_painting_sheet.py <output_png>
"""
import os
import sys

from PIL import Image

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sheet = Image.open(os.path.join(ROOT, "textures", "painting", "paintings_kristoffer_zetterstrand.png")).convert("RGBA")
# the frame: an oak plank border around the leather backing
frame = Image.open(os.path.join(ROOT, "textures", "blocks", "planks_oak.png")).convert("RGBA")
back = Image.open(os.path.join(ROOT, "textures", "blocks", "itemframe_background.png")).convert("RGBA")
frame.paste(back.crop((1, 1, 15, 15)), (1, 1))
sheet.paste(frame, (128, 64))
sheet.save(sys.argv[1])
