#!/usr/bin/env python3
"""Draws the two controllers of the controls screen for the installer, so that it carries no photo of anyone's. Writes controls_wii.png (200x200) and controls_gc.png (256x200)."""
import os

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
S = 8  # drawn this much larger, then reduced


def canvas(w, h):
	image = Image.new("RGBA", (w * S, h * S), (0, 0, 0, 0))
	return image, ImageDraw.Draw(image)


def box(d, x0, y0, x1, y1, r, fill, line=(120, 124, 130, 255), width=1.2):
	d.rounded_rectangle([v * S for v in (x0, y0, x1, y1)], r * S, fill, line, int(width * S))


def disc(d, x, y, r, fill, line=(120, 124, 130, 255), width=1.0):
	d.ellipse([(x - r) * S, (y - r) * S, (x + r) * S, (y + r) * S], fill, line, int(width * S))


def cross(d, x, y, r, t, fill, line):
	pts = [(-t, -r), (t, -r), (t, -t), (r, -t), (r, t), (t, t), (t, r), (-t, r), (-t, t), (-r, t), (-r, -t), (-t, -t)]
	pts = [((x + a) * S, (y + b) * S) for a, b in pts]
	d.polygon(pts, fill)
	d.line(pts + pts[:2], line, S, joint="curve")


def finish(image, name):
	image.resize((image.width // S, image.height // S), Image.LANCZOS).save(os.path.join(HERE, name))


white, grey, dark = (240, 242, 245, 255), (205, 209, 215, 255), (120, 124, 130, 255)

image, d = canvas(200, 200)
box(d, 38, 12, 82, 188, 9, white)  # the remote
disc(d, 47, 22, 2.6, (225, 80, 80, 255))
cross(d, 60, 42, 11, 3.8, grey, dark)
disc(d, 60, 70, 8.5, grey)
for x in (47, 60, 73):
	disc(d, x, 98, 3.6, grey)
for i in range(4):
	box(d, 52, 110 + i * 3.2, 68, 111 + i * 3.2, 0.4, dark, dark, 0.2)
disc(d, 60, 138, 5.2, grey)
disc(d, 60, 156, 5.2, grey)
for i in range(4):
	box(d, 47 + i * 7.6, 174, 50.4 + i * 7.6, 177, 0.6, (90, 170, 235, 255) if i == 0 else grey, dark, 0.5)
d.line([(v[0] * S, v[1] * S) for v in ((139, 118), (139, 150), (150, 170), (168, 176), (182, 168))], (215, 218, 223, 255), 4 * S, joint="curve")
box(d, 174, 158, 190, 172, 3, grey)
box(d, 118, 24, 160, 122, 20, white)  # the nunchuk
disc(d, 139, 50, 14, grey)
disc(d, 139, 50, 8.5, white)
box(d, 126, 14, 152, 27, 5, grey)
finish(image, "controls_wii.png")

image, d = canvas(256, 200)
body, edge = (92, 84, 168, 255), (62, 56, 122, 255)
d.line([(128 * S, 4 * S), (128 * S, 50 * S)], (50, 50, 60, 255), 5 * S)
for x0, x1, tilt in ((14, 78, 1), (178, 242, -1)):  # grips, then the body over their inner edges
	d.polygon([(v[0] * S, v[1] * S) for v in ((x0, 80), (x1, 80), (x1 - 12 if tilt > 0 else x1 - 14, 176), (x0 + 14 if tilt > 0 else x0 + 12, 176))], body, edge)
	disc(d, (x0 + x1) / 2 + tilt, 172, 18, body, body)
box(d, 22, 28, 88, 48, 9, grey)
box(d, 168, 28, 234, 48, 9, grey)
box(d, 12, 38, 244, 122, 38, body, edge)
disc(d, 128, 134, 34, body, body)
disc(d, 58, 76, 22, (70, 64, 134, 255), edge)
disc(d, 58, 76, 13, grey)
cross(d, 98, 118, 14, 5, grey, dark)
disc(d, 158, 118, 17, (70, 64, 134, 255), edge)
disc(d, 158, 118, 10, (244, 200, 60, 255))
disc(d, 128, 78, 5, grey)
disc(d, 196, 78, 13, (62, 176, 140, 255))
disc(d, 172, 94, 7, (214, 74, 74, 255))
box(d, 216, 62, 228, 90, 6, grey)
box(d, 182, 48, 210, 59, 5, grey)
finish(image, "controls_gc.png")
