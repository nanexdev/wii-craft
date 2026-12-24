#!/usr/bin/env python3
"""Packs the installer: one web page with the game, the recipes for its textures and sounds, and the sound converter in it. It holds nothing of Minecraft's.

Usage: build.py [output.html], after "make". By default writes handoff/release/Wii-Blocks-Installer.html.
"""
import ast
import base64
import json
import os
import re
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.dont_write_bytecode = True
import prepare_block_atlas
import prepare_item_atlas
import prepare_sounds
import prepare_spawn_egg_textures


def read(*path, mode="r"):
	with open(os.path.join(*path), mode) as f:
		return f.read()


def bare(name):
	return name[:-4] if name.endswith(".png") else name


def block_recipe():
	"""The tiles of the block sheet in order, read out of prepare_block_atlas.py: its list, then the loops of main()."""
	tiles = [["tint", bare(n), list(t)] if t else ["", bare(n)] for n, t in prepare_block_atlas.TILE_SOURCES]
	main = next(n for n in ast.parse(read(ROOT, "tools", "prepare_block_atlas.py")).body if isinstance(n, ast.FunctionDef) and n.name == "main")
	for node in main.body:
		text = ast.unparse(node)
		if "tiles.append" not in text:
			continue
		if isinstance(node, ast.Expr):
			tiles.append(["", bare(node.value.args[0].args[1].value)])
			continue
		names = [bare(n) for n in ast.literal_eval(node.iter)]
		if "range(8)" in text:
			tiles += [["stem", n, age] for n in names for age in range(8)]
		elif "multiply" in text:
			color = ast.literal_eval(re.search(r"\(TILE_SIZE, TILE_SIZE\), (\([^)]*\))", text).group(1))
			tiles += [["multiply", n, list(color[:3])] for n in names]
		else:
			tiles += [["", n] for n in names]
	return tiles


def item_recipe():
	names = prepare_item_atlas.read_texture_names()
	main = next(n for n in ast.parse(read(ROOT, "tools", "prepare_item_atlas.py")).body if isinstance(n, ast.FunctionDef) and n.name == "main")
	extra = next(ast.literal_eval(n.value) for n in main.body if isinstance(n, ast.Assign) and n.targets[0].id == "extra")
	return names + [None] * (prepare_item_atlas.MAX_ITEMS - len(names) - len(extra)) + extra


def sound_recipe():
	"""[hash of the file in Minecraft's assets, channels, quality, rate, seconds or 0, the places it goes to]"""
	assets = prepare_sounds.find_assets(None)
	objects = json.loads(read(assets, "indexes", "1.7.10.json"))["objects"]
	jobs = {}
	for key, rel, channels, quality, rate in prepare_sounds.build_jobs(assets, objects):
		how = (objects[key]["hash"], channels, quality / 10, rate, prepare_sounds.longest(rel) or 0)
		jobs.setdefault(how, []).append(rel)
	return [list(how) + [places] for how, places in jobs.items()]


def sheets():
	"""Every texture the Makefile stages."""
	make = read(ROOT, "Makefile")
	names = re.search(r"^TEXTURE_ASSETS := (.*)$", make, re.M).group(1) + " " + re.search(r"^PET_TPLS := (.*)$", make, re.M).group(1)
	names = re.findall(r"(\w+)\.tpl", names)
	coats = re.search(r"^HORSE_TPLS := \$\(foreach n,([^,]*),", make, re.M).group(1).split()
	return sorted(set(names + ["mob_horse_" + c for c in coats]))


def recipe():
	return {"sheets": sheets(), "blocks": block_recipe(), "items": item_recipe(), "eggs": {bare(n): c for n, c in prepare_spawn_egg_textures.EGGS.items()}, "sounds": sound_recipe()}


def packed(data):
	z = zlib.compressobj(9, zlib.DEFLATED, -15)
	return base64.b64encode(z.compress(data) + z.flush()).decode()


def main():
	if sys.argv[1:] == ["--recipe"]:
		print(json.dumps(recipe()))
		return
	out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "handoff", "release", "Wii-Blocks-Installer.html")
	version = re.search(r"<version>(.*)</version>", read(ROOT, "tools", "package", "meta.xml")).group(1)
	page = read(HERE, "page.html")
	parts = {
		"VERSION": version,
		"ASSETS_JS": read(HERE, "assets.js"),
		"RECIPE": json.dumps(recipe(), separators=(",", ":")),
		"GAME": packed(read(ROOT, "wii-blocks.dol", mode="rb")),
		"META": packed(read(ROOT, "tools", "package", "meta.xml", mode="rb")),
		"CONVERTER": packed(read(HERE, "convert.wasm", mode="rb")),
		"CONTROLS_WII": packed(read(HERE, "controls_wii.png", mode="rb")),
		"CONTROLS_GC": packed(read(HERE, "controls_gc.png", mode="rb")),
		"LICENSES": read(HERE, "licenses.txt").replace("&", "&amp;").replace("<", "&lt;"),
	}
	for name, text in parts.items():
		assert page.count("{{%s}}" % name) >= 1, name
		page = page.replace("{{%s}}" % name, text)
	with open(out, "w") as f:
		f.write(page)
	print("%s: %.1f MB, version %s" % (out, len(page) / 1e6, version))


if __name__ == "__main__":
	main()
