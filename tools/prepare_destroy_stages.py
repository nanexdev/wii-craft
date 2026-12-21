#!/usr/bin/env python3
"""Stacks the ten block-break crack stages into one 16x160 sheet.

Stage n occupies rows 16n to 16n+15, so the game can pick a stage with a V range of n/10 to (n+1)/10.
Usage: prepare_destroy_stages.py OUTPUT.png
"""

import sys
from pathlib import Path

from PIL import Image


STAGE_SIZE = 16
STAGE_COUNT = 10
BLOCKS_DIR = Path(__file__).resolve().parents[1] / "textures" / "blocks"


def load_stage(index):
        name = f"destroy_stage_{index}.png"
        image = Image.open(BLOCKS_DIR / name).convert("RGBA")
        if image.size != (STAGE_SIZE, STAGE_SIZE):
                raise ValueError(f"{name} must be {STAGE_SIZE}x{STAGE_SIZE}, got {image.size}")
        return image


def main():
        if len(sys.argv) != 2:
                print("usage: prepare_destroy_stages.py OUTPUT.png", file=sys.stderr)
                return 2

        sheet = Image.new("RGBA", (STAGE_SIZE, STAGE_SIZE * STAGE_COUNT), (0, 0, 0, 0))
        for index in range(STAGE_COUNT):
                sheet.paste(load_stage(index), (0, index * STAGE_SIZE))
        sheet.save(sys.argv[1])
        return 0


if __name__ == "__main__":
        sys.exit(main())
