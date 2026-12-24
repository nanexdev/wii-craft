#!/usr/bin/env python3
"""Turns what tools/truth/Tabs.java prints, the creative tabs of the 1.7.10 jar in their own order, into source/creative_list.h.

Usage: make_creative_list.py <tabs.txt> > source/creative_list.h
"""
import collections
import re
import sys

EGGS = {50: "CREEPER", 51: "SKELETON", 52: "SPIDER", 54: "ZOMBIE", 55: "SLIME", 56: "GHAST", 57: "ZOMBIE_PIGMAN", 58: "ENDERMAN", 59: "CAVE_SPIDER", 60: "SILVERFISH", 61: "BLAZE",
	62: "MAGMA_CUBE", 65: "BAT", 66: "WITCH", 90: "PIG", 91: "SHEEP", 92: "COW", 93: "CHICKEN", 94: "SQUID", 95: "WOLF", 96: "MOOSHROOM", 98: "OCELOT", 100: "HORSE", 120: "VILLAGER"}
ENCHANTMENTS = [0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 32, 33, 34, 35, 48, 49, 50, 51, 61, 62]
# the jar's number for each potion and the port's POT_ name; its bits for longer and stronger mean nothing on a potion that has no such form
POTIONS = {0: "WATER", 1: "REGEN", 2: "SWIFT", 3: "FIRE_RES", 4: "POISON", 5: "HEAL", 6: "NIGHT", 8: "WEAK", 9: "STRENGTH", 10: "SLOW", 12: "HARM", 13: "BREATH", 14: "INVIS"}
STRONG, INSTANT = (1, 2, 4, 5, 9, 12), (5, 12)
SKIP = r"BOW_PULLING|ROD_CAST|COMPASS_|CLOCK_|SPAWN_EGG|POTION|ENCHANTED_BOOK"

names = dict(re.findall(r'\{ ((?:BLOCK|ITEM)_\w+), "([^"]*)" \}', open("source/recipes.c").read()))
port = collections.defaultdict(list)
def add(key):
	port[names.get(key) or " ".join(w.capitalize() for w in key.split("_")[1:])].append(key)
for path in ("source/block_list.h", "source/block2_list.h"):
	for line in open(path):
		m = re.match(r"\s*BLOCK_ENTRY\((\w+)", line)
		if m and "BF_PLACEABLE" in line: add("BLOCK_" + m[1])
for line in open("source/item_list.h"):
	m = re.match(r"\s*ITEM_ENTRY\((\w+)", line)
	if m and not re.search(SKIP, m[1]) and m[1] not in ("MAP", "WRITTEN_BOOK", "FIREWORKS", "COMMAND_BLOCK_MINECART"): add("ITEM_" + m[1])
eggs = set(re.findall(r"ITEM_ENTRY\(SPAWN_EGG_(\w+?),", open("source/item_list.h").read()))

rows = [l.rstrip("\n").split("|") for l in open(sys.argv[1], encoding="utf-8", errors="replace") if l.startswith("T|")]
titles = {(r[2], r[3]): r[5] for r in rows if r[1] != "5"}
tabs, used, bad = collections.defaultdict(list), {}, []
for r in rows:
	tab, ident, damage = int(r[1]), int(r[2]), int(r[3])
	if ident == 373:
		kind = damage & 15
		wear = "POT_" + POTIONS[kind] + (" | POT_LONG" if damage & 64 and kind not in INSTANT else "") + (" | POT_STRONG" if damage & 32 and kind in STRONG else "")
		entry = ("ITEM_SPLASH_POTION" if damage & 16384 else "ITEM_POTION", wear)
	elif ident == 383:
		if EGGS[damage] not in eggs: bad.append(r); continue
		entry = ("ITEM_SPAWN_EGG_" + EGGS[damage], 0)
	elif ident == 403:
		level, ench = re.search(r"lvl:(\d+)s,id:(\d+)s", r[6]).groups()
		entry = ("ITEM_ENCHANTED_BOOK", ENCHANTMENTS.index(int(ench)) | int(level) << 5)
	elif ident == 145: entry = ("BLOCK_ANVIL", damage)
	else:
		key = (r[2], r[3])
		if key not in used:
			found = port.get(titles.get(key, r[5]), [])
			if not found: bad.append(r); continue
			used[key] = found.pop(0)
		entry = (used[key], 0)
	tabs[tab].append(entry)
if bad:
	sys.exit("no item here for:\n" + "\n".join("|".join(r) for r in bad))
print("/* The creative tabs of 1.7.10 in the jar's order, 5 being everything there is to search. Made by tools/make_creative_list.py: do not edit.")
print(" * The number is an anvil's damage, a potion's wear, or an enchanted book's enchantment with its level from bit 5 up. */")
for tab in sorted(tabs):
	print("static const CreativeEntry creative_tab_%d[] = {" % tab)
	line = "\t"
	for item, what in tabs[tab]:
		cell = "{ %s, %s }, " % (item, what)
		if len(line) + len(cell) > 200: print(line.rstrip()); line = "\t"
		line += cell
	print(line.rstrip())
	print("};")
print("#define CREATIVE_LONGEST %d" % max(len(t) for t in tabs.values()))
for left in port.values():
	for key in left: print("left over: " + key, file=sys.stderr)
