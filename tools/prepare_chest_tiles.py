"""Builds the block tiles of the chest and the empty tile from the vanilla chest model sheet (textures/entity/chest/normal.png, 64x64).
The chest block is 14 wide, deep and tall, drawn from 1 to 15 across and from 0 to 14 up, so each face art sits in the tile where the box maps it:
sides at (1,2), the top and the lid underside at (1,1), the latch at its own offsets. Run from the repository root."""
from PIL import Image

sheet = Image.open("textures/entity/chest/normal.png").convert("RGBA")
out = "textures/blocks/"

def tile(parts):
    t = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
    for box, at in parts:
        t.paste(sheet.crop(box), at)
    return t

def side(strip_x):
    # five lid rows, then the body without the row the lid covers
    return [((strip_x, 14, strip_x + 14, 19), (1, 2)), ((strip_x, 34, strip_x + 14, 43), (1, 7))]

tile(side(0)).save(out + "chest_side.png")
tile(side(14)).save(out + "chest_front.png")
tile([((14, 0, 28, 14), (1, 1))]).save(out + "chest_top.png")
tile([((28, 0, 42, 14), (1, 1))]).save(out + "chest_inner.png")
# latch: 2x4 front at (7,5), its 1 wide sides in column 15 and its top in row 15, the places the box maps to
tile([((1, 1, 3, 5), (7, 5)), ((0, 1, 1, 5), (15, 5)), ((1, 0, 3, 1), (7, 15))]).save(out + "chest_latch.png")
Image.new("RGBA", (16, 16), (0, 0, 0, 0)).save(out + "bed_empty.png")
