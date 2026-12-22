"""Builds the block tiles of the chest and the empty tile from the vanilla chest model sheet (textures/entity/chest/normal.png, 64x64).
The chest block is 14 wide, deep and tall, drawn from 1 to 15 across and from 0 to 14 up, so each face art sits in the tile where the box maps it:
sides at (1,2), the top and the lid underside at (1,1), the latch at its own offsets. Run from the repository root."""
from PIL import Image

out = "textures/blocks/"

def tile(parts):
    t = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
    for box, at in parts:
        t.paste(sheet.crop(box), at)
    return t

def under(box, at):
    # the model is drawn upside down, so a face seen from below reads the sheet bottom up
    t = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
    t.paste(sheet.crop(box).transpose(Image.FLIP_TOP_BOTTOM), at)
    return t

def side(strip_x):
    # five lid rows, then the body without the row the lid covers
    return [((strip_x, 14, strip_x + 14, 19), (1, 2)), ((strip_x, 34, strip_x + 14, 43), (1, 7))]

# the ender chest has the same model with its own sheet
for sheet_name, prefix in (("normal", "chest_"), ("ender", "ender_")):
    sheet = Image.open("textures/entity/chest/%s.png" % sheet_name).convert("RGBA")
    # strips along the sheet: 0 left (west when facing south), 14 front, 28 right, 42 back (the same art as the right)
    tile(side(0)).save(out + prefix + "side.png")
    tile(side(14)).save(out + prefix + "front.png")
    tile(side(28)).save(out + prefix + "back.png")
    tile([((14, 0, 28, 14), (1, 1))]).save(out + prefix + "top.png")
    under((28, 19, 42, 33), (1, 1)).save(out + prefix + "bottom.png")
    tile([((14, 19, 28, 33), (1, 1))]).save(out + prefix + "inner.png")  # the body's rim around its black inside
    under((28, 0, 42, 14), (1, 1)).save(out + prefix + "lid_inner.png")
    # latch: 2x4 front at (7,5), its 1 wide left side in column 15 and right side in column 0, its top in row 15 and bottom in row 0, the places the box maps to
    tile([((1, 1, 3, 5), (7, 5)), ((0, 1, 1, 5), (15, 5)), ((3, 1, 4, 5), (0, 5)), ((1, 0, 3, 1), (7, 15)), ((3, 0, 5, 1), (7, 0))]).save(out + prefix + "latch.png")
Image.new("RGBA", (16, 16), (0, 0, 0, 0)).save(out + "bed_empty.png")
