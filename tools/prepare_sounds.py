#!/usr/bin/env python3
"""
Stages Minecraft 1.7.10 block, liquid, mob, and music sounds from a local install.

The Mojang audio is not part of this repository. This script reads the files from your own
1.7.10 install and writes transcoded copies to an output folder, which must be outside the repo.
Copy that folder to the root of the SD card, so the layout matches the game's paths:

  sd:/wii-blocks/sounds/dig/<group><n>.ogg     block break sounds (mono)
  sd:/wii-blocks/sounds/step/<group><n>.ogg    footstep sounds (mono)
  sd:/wii-blocks/sounds/liquid/<name><n>.ogg   splash, swim, water and lava sounds (mono)
  sd:/wii-blocks/sounds/random/<name><n>.ogg   bow.ogg shot and bowhit hits (mono)
	sd:/wii-blocks/sounds/mob/<mob>/<event><n>.ogg mob ambient, hurt, death and step sounds (mono)
  sd:/wii-blocks/music/survival/<track>.ogg    survival in-game music (stereo)
  sd:/wii-blocks/music/creative/<track>.ogg    creative in-game music (stereo)
  sd:/wii-blocks/music/nether/<track>.ogg      music of the Nether (stereo)
  sd:/wii-blocks/music/end/<track>.ogg         music of the End and of its dragon (stereo)

Requires ffmpeg with the libvorbis encoder.

Usage:
  python3 tools/prepare_sounds.py --out "/home/you/Documents/Wii Stuff/sd-wii-blocks"
  python3 tools/prepare_sounds.py --assets ~/.minecraft/assets --out ... --index 1.7.10
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

ASSET_CANDIDATES = [
	os.path.expanduser("~/.local/share/PrismLauncher/assets"),
	os.path.expanduser("~/.minecraft/assets"),
]

GROUPS = ["cloth", "grass", "gravel", "sand", "snow", "stone", "wood", "glass", "ladder"]
MAX_VARIANTS = 9
SURVIVAL_TRACKS = ["calm1", "calm2", "calm3", "hal1", "hal2", "hal3", "hal4",
	"nuance1", "nuance2", "piano1", "piano2", "piano3"]
NETHER_TRACKS = ["nether1", "nether2", "nether3", "nether4"]
END_TRACKS = ["end", "boss"]
CREATIVE_TRACKS = ["creative1", "creative2", "creative3", "creative4", "creative5", "creative6"]
# Liquid sounds: index name -> output name. Variants are numbered so the game loads each set the same way.
LIQUID_SOUNDS = [
	("splash", "splash1"), ("splash2", "splash2"),
	("swim1", "swim1"), ("swim2", "swim2"), ("swim3", "swim3"), ("swim4", "swim4"),
	("water", "water1"), ("lava", "lava1"), ("lavapop", "lavapop1"),
]

# Each mob event maps to the 1.7.10 sound events that vanilla plays for it (names from sounds.json). Several names are joined into one pool, which weights the pick by how many clips each has.
# SPECIAL is a one-off cue (jump, teleport, shake); the *_big events are the larger slimes' version, and the horse and wolf use them for their extra cues.
# Creepers and squid have no ambient sound in vanilla, as the entities return none; wild ocelots are silent in the game code.
MOB_SOUND_EVENTS = {
	"pig": {"ambient": ["mob.pig.say"], "hurt": ["mob.pig.say"], "death": ["mob.pig.death"], "step": ["mob.pig.step"], "special": ["mob.horse.leather"]},
	"cow": {"ambient": ["mob.cow.say"], "hurt": ["mob.cow.hurt"], "death": ["mob.cow.hurt"], "step": ["mob.cow.step"]},
	"sheep": {"ambient": ["mob.sheep.say"], "hurt": ["mob.sheep.say"], "death": ["mob.sheep.say"], "step": ["mob.sheep.step"], "special": ["mob.sheep.shear"]},
	"chicken": {"ambient": ["mob.chicken.say"], "hurt": ["mob.chicken.hurt"], "death": ["mob.chicken.hurt"], "step": ["mob.chicken.step"], "special": ["mob.chicken.plop"]},
	"zombie": {"ambient": ["mob.zombie.say"], "hurt": ["mob.zombie.hurt"], "death": ["mob.zombie.death"], "step": ["mob.zombie.step"], "attack": ["mob.zombie.wood"], "special": ["mob.zombie.remedy"], "hurt_big": ["mob.zombie.unfect"], "death_big": ["mob.zombie.woodbreak"], "special_big": ["mob.zombie.infect"]},
	"skeleton": {"ambient": ["mob.skeleton.say"], "hurt": ["mob.skeleton.hurt"], "death": ["mob.skeleton.death"], "step": ["mob.skeleton.step"]},
	"creeper": {"hurt": ["mob.creeper.say"], "death": ["mob.creeper.death"]},
	"spider": {"ambient": ["mob.spider.say"], "hurt": ["mob.spider.say"], "death": ["mob.spider.death"], "step": ["mob.spider.step"]},
	"wolf": {"ambient": ["mob.wolf.bark"], "hurt": ["mob.wolf.hurt"], "death": ["mob.wolf.death"], "step": ["mob.wolf.step"], "attack": ["mob.wolf.growl"], "special": ["mob.wolf.whine"], "special_big": ["mob.wolf.panting"], "hurt_big": ["mob.wolf.shake"]},
	"ocelot": {"ambient": ["mob.cat.meow", "mob.cat.purreow"], "hurt": ["mob.cat.hitt"], "death": ["mob.cat.hitt"], "special": ["mob.cat.purr"]},
	"enderman": {"ambient": ["mob.endermen.idle"], "hurt": ["mob.endermen.hit"], "death": ["mob.endermen.death"], "attack": ["mob.endermen.scream"], "special": ["mob.endermen.portal"], "special_big": ["mob.endermen.stare"]},
	"cave_spider": {"ambient": ["mob.spider.say"], "hurt": ["mob.spider.say"], "death": ["mob.spider.death"], "step": ["mob.spider.step"]},
	"zombie_pigman": {"ambient": ["mob.zombiepig.zpig"], "hurt": ["mob.zombiepig.zpighurt"], "death": ["mob.zombiepig.zpigdeath"], "step": ["mob.zombie.step"], "attack": ["mob.zombiepig.zpigangry"]},
	"squid": {},
	"mooshroom": {"ambient": ["mob.cow.say"], "hurt": ["mob.cow.hurt"], "death": ["mob.cow.hurt"], "step": ["mob.cow.step"], "special": ["mob.sheep.shear"]},
	"bat": {"ambient": ["mob.bat.idle"], "hurt": ["mob.bat.hurt"], "death": ["mob.bat.death"], "step": ["mob.bat.takeoff"]},
	"slime": {"hurt": ["mob.slime.small"], "death": ["mob.slime.small"], "special": ["mob.slime.small"], "hurt_big": ["mob.slime.big"], "death_big": ["mob.slime.big"], "special_big": ["mob.slime.big"]},
	"magma_cube": {"hurt": ["mob.magmacube.small"], "death": ["mob.magmacube.small"], "special": ["mob.magmacube.small"], "hurt_big": ["mob.magmacube.big"], "death_big": ["mob.magmacube.big"], "special_big": ["mob.magmacube.big"]},
	"ghast": {"ambient": ["mob.ghast.moan"], "hurt": ["mob.ghast.scream"], "death": ["mob.ghast.death"], "step": ["mob.ghast.charge"], "attack": ["mob.ghast.fireball"]},
	"blaze": {"ambient": ["mob.blaze.breathe"], "hurt": ["mob.blaze.hit"], "death": ["mob.blaze.death"], "attack": ["mob.ghast.fireball"]},
	"snow_golem": {"hurt": ["game.neutral.hurt"], "death": ["game.neutral.die"]},
	"villager": {"ambient": ["mob.villager.idle"], "hurt": ["mob.villager.hit"], "death": ["mob.villager.death"], "attack": ["mob.villager.haggle"], "special": ["mob.villager.yes"], "special_big": ["mob.villager.no"]},
	"iron_golem": {"hurt": ["mob.irongolem.hit"], "death": ["mob.irongolem.death"], "step": ["mob.irongolem.walk"], "attack": ["mob.irongolem.throw"]},
	"donkey": {"ambient": ["mob.horse.donkey.idle"], "hurt": ["mob.horse.donkey.hit"], "death": ["mob.horse.donkey.death"], "step": ["mob.horse.soft"], "attack": ["mob.horse.donkey.angry"], "special": ["mob.horse.leather"], "hurt_big": ["mob.horse.jump"], "death_big": ["mob.horse.land"], "gallop": ["mob.horse.gallop"], "wood": ["mob.horse.wood"]},
	"skeleton_horse": {"ambient": ["mob.horse.skeleton.idle"], "hurt": ["mob.horse.skeleton.hit"], "death": ["mob.horse.skeleton.death"], "step": ["mob.horse.soft"], "special": ["mob.horse.leather"], "hurt_big": ["mob.horse.jump"], "death_big": ["mob.horse.land"], "gallop": ["mob.horse.gallop"], "wood": ["mob.horse.wood"]},
	"zombie_horse": {"ambient": ["mob.horse.zombie.idle"], "hurt": ["mob.horse.zombie.hit"], "death": ["mob.horse.zombie.death"], "step": ["mob.horse.soft"], "special": ["mob.horse.leather"], "hurt_big": ["mob.horse.jump"], "death_big": ["mob.horse.land"], "gallop": ["mob.horse.gallop"], "wood": ["mob.horse.wood"]},
	"horse": {"ambient": ["mob.horse.idle"], "hurt": ["mob.horse.hit"], "death": ["mob.horse.death"], "step": ["mob.horse.soft"], "attack": ["mob.horse.angry"], "special": ["mob.horse.leather"], "special_big": ["mob.horse.armor"], "hurt_big": ["mob.horse.jump"], "death_big": ["mob.horse.land"], "gallop": ["mob.horse.gallop"], "wood": ["mob.horse.wood"], "breathe": ["mob.horse.breathe"]},
	"witch": {"hurt": ["game.hostile.hurt"], "death": ["game.hostile.die"]},
	"giant": {"hurt": ["game.hostile.hurt"], "death": ["game.hostile.die"]},
	"wither": {"ambient": ["mob.wither.idle"], "hurt": ["mob.wither.hurt"], "death": ["mob.wither.death"], "attack": ["mob.wither.shoot"], "special": ["mob.wither.spawn"]},
	"ender_dragon": {"ambient": ["mob.enderdragon.growl"], "hurt": ["mob.enderdragon.hit"], "death": ["mob.enderdragon.end"], "special": ["mob.enderdragon.wings"]},
	"ender_crystal": {},
	"firework": {"ambient": ["fireworks.launch"], "hurt": ["fireworks.blast"], "death": ["fireworks.largeBlast"], "attack": ["fireworks.twinkle"], "hurt_big": ["fireworks.blast_far"], "death_big": ["fireworks.largeBlast_far"], "special_big": ["fireworks.twinkle_far"]}, # not a mob: loaded the same way
	"portal": {"ambient": ["portal.portal"], "special": ["portal.trigger"]}, # not a mob either
	"silverfish": {"ambient": ["mob.silverfish.say"], "hurt": ["mob.silverfish.hit"], "death": ["mob.silverfish.kill"], "step": ["mob.silverfish.step"]},
}
MOB_VARIANT_CAP = 4 # as MOB_SFX_VARIANTS in source/sound.c

# random.bow and random.bowhit, staged as numbered variants like the other sets.
RANDOM_SOUNDS = [("explode1", "explode1"), ("explode2", "explode2"), ("explode3", "explode3"), ("explode4", "explode4"), ("bow", "bow1"), ("bowhit1", "bowhit1"), ("bowhit2", "bowhit2"), ("bowhit3", "bowhit3"), ("bowhit4", "bowhit4"), ("pop", "pop1"), ("splash", "splash1"), ("orb", "orb1"), ("fizz", "fizz1"), ("fuse", "fuse1"), ("anvil_land", "anvil1"), ("anvil_use", "anvil_use1"), ("anvil_break", "anvil_break1"), ("eat1", "eat1"), ("eat2", "eat2"), ("eat3", "eat3"), ("burp", "burp1"), ("break", "break1"), ("chestopen", "chestopen1"), ("chestclosed", "chestclosed1"), ("drink", "drink1")]

# The jukebox discs, in the order of the ITEM_RECORD_* items
RECORDS = ["11", "13", "blocks", "cat", "chirp", "far", "mall", "mellohi", "stal", "strad", "wait", "ward"]

SFX_RATE = 48000 # the Wii mixer runs at 48 kHz, and a clip at any other rate is resampled with audible aliasing on bright sounds
SFX_QUALITY = 4
MUSIC_RATE = 22050
MUSIC_QUALITY = 6


def find_assets(path):
	if path:
		return path
	for candidate in ASSET_CANDIDATES:
		if os.path.isfile(os.path.join(candidate, "indexes", "1.7.10.json")):
			return candidate
	sys.exit("No 1.7.10 asset index found. Pass --assets DIR.")


def load_sound_events(assets, objects):
	"""sounds.json of the asset index: event name -> list of sound ids such as mob/pig/say1."""
	digest = objects["minecraft/sounds.json"]["hash"]
	with open(os.path.join(assets, "objects", digest[:2], digest), encoding="utf-8") as f:
		return {name: [s if isinstance(s, str) else s["name"] for s in entry["sounds"]] for name, entry in json.load(f).items()}


def build_mob_sound_jobs(assets, objects):
	events = load_sound_events(assets, objects)
	jobs = []
	for mob, table in MOB_SOUND_EVENTS.items():
		for event, names in table.items():
			ids = []
			for name in names:
				ids += events[name]
			# Pools that join events (wolf) keep every event's share: interleave before cutting to the cap.
			if len(names) > 1:
				pools = [events[name] for name in names]
				ids = [pool[n] for n in range(max(len(p) for p in pools)) for pool in pools if n < len(pool)]
			for variant, sound in enumerate(ids[:MOB_VARIANT_CAP], 1):
				jobs.append(("minecraft/sounds/%s.ogg" % sound, "sounds/mob/%s/%s%d.ogg" % (mob, event, variant), 1, SFX_QUALITY, SFX_RATE))
	return jobs


def build_random_sound_jobs(objects):
	jobs = []
	for name, out_name in RANDOM_SOUNDS:
		jobs.append(("minecraft/sounds/random/%s.ogg" % name, "sounds/random/%s.ogg" % out_name, 1, SFX_QUALITY, SFX_RATE))
	for n in (1, 2, 3):
		jobs.append(("minecraft/sounds/damage/hit%d.ogg" % n, "sounds/random/hurt%d.ogg" % n, 1, SFX_QUALITY, SFX_RATE)) # game.player.hurt and game.neutral.hurt
	jobs.append(("minecraft/sounds/damage/fallbig.ogg", "sounds/random/fallbig1.ogg", 1, SFX_QUALITY, SFX_RATE))
	jobs.append(("minecraft/sounds/damage/fallsmall.ogg", "sounds/random/fallsmall1.ogg", 1, SFX_QUALITY, SFX_RATE))
	for name in ("door_open", "door_close", "levelup"): # BlockDoor (level event 1003) and EntityPlayer.addExperienceLevel
		jobs.append(("minecraft/sounds/random/%s.ogg" % name, "sounds/random/%s1.ogg" % name, 1, SFX_QUALITY, SFX_RATE))
	for name in ("out", "in"): # tile.piston
		jobs.append(("minecraft/sounds/tile/piston/%s.ogg" % name, "sounds/random/piston_%s1.ogg" % name, 1, SFX_QUALITY, SFX_RATE))
	for name in ("harp", "bd", "snare", "hat", "bassattack"): # the five note block instruments
		jobs.append(("minecraft/sounds/note/%s.ogg" % name, "sounds/note/%s1.ogg" % name, 1, SFX_QUALITY, SFX_RATE))
	for out_n, n in enumerate((1, 4, 6, 9, 13), 1): # ambient.cave.cave: five of the thirteen, as each costs memory
		jobs.append(("minecraft/sounds/ambient/cave/cave%d.ogg" % n, "sounds/ambient/cave%d.ogg" % out_n, 1, SFX_QUALITY, SFX_RATE))
	for name, count in (("rain", 4), ("thunder", 2)): # ambient.weather
		for n in range(1, count + 1):
			jobs.append(("minecraft/sounds/ambient/weather/%s%d.ogg" % (name, n), "sounds/ambient/%s%d.ogg" % (name, n), 1, SFX_QUALITY, SFX_RATE))
	jobs.append(("minecraft/sounds/minecart/base.ogg", "sounds/random/minecart1.ogg", 1, SFX_QUALITY, SFX_RATE)) # minecart.base
	jobs.append(("minecraft/sounds/minecart/inside.ogg", "sounds/random/minecart_inside1.ogg", 1, SFX_QUALITY, SFX_RATE)) # minecart.inside, for who rides it
	jobs.append(("minecraft/sounds/fire/fire.ogg", "sounds/random/fire1.ogg", 1, SFX_QUALITY, SFX_RATE)) # fire.fire, played as a crackle
	jobs.append(("minecraft/sounds/fire/ignite.ogg", "sounds/random/ignite1.ogg", 1, SFX_QUALITY, SFX_RATE)) # fire.ignite, flint and steel
	return jobs


def build_jobs(assets, objects, mobs_only=False):
	"""Returns (index key, output path relative to the output folder, channels, quality, rate) for every file the game uses."""
	if mobs_only:
		return build_mob_sound_jobs(assets, objects) + build_random_sound_jobs(objects)
	jobs = []
	for kind, folder in (("dig", "dig"), ("step", "step")):
		for group in GROUPS:
			for n in range(1, MAX_VARIANTS + 1):
				key = "minecraft/sounds/%s/%s%d.ogg" % (kind, group, n)
				if key in objects:
					jobs.append((key, "sounds/%s/%s%d.ogg" % (folder, group, n), 1, SFX_QUALITY, SFX_RATE))
	for n in range(1, 4): # dig.glass lives under random/ in the 1.7.10 index
		key = "minecraft/sounds/random/glass%d.ogg" % n
		if key in objects:
			jobs.append((key, "sounds/dig/glass%d.ogg" % n, 1, SFX_QUALITY, SFX_RATE))
	for name, out_name in LIQUID_SOUNDS:
		key = "minecraft/sounds/liquid/%s.ogg" % name
		if key in objects:
			jobs.append((key, "sounds/liquid/%s.ogg" % out_name, 1, SFX_QUALITY, SFX_RATE))
	for track in SURVIVAL_TRACKS:
		jobs.append(("minecraft/sounds/music/game/%s.ogg" % track, "music/survival/%s.ogg" % track, 2, MUSIC_QUALITY, MUSIC_RATE))
	for track in CREATIVE_TRACKS:
		jobs.append(("minecraft/sounds/music/game/creative/%s.ogg" % track, "music/creative/%s.ogg" % track, 2, MUSIC_QUALITY, MUSIC_RATE))
	for track in NETHER_TRACKS:
		jobs.append(("minecraft/sounds/music/game/nether/%s.ogg" % track, "music/nether/%s.ogg" % track, 2, MUSIC_QUALITY, MUSIC_RATE))
	for track in END_TRACKS:
		jobs.append(("minecraft/sounds/music/game/end/%s.ogg" % track, "music/end/%s.ogg" % track, 2, MUSIC_QUALITY, MUSIC_RATE))
	for n in range(1, 5):
		jobs.append(("minecraft/sounds/music/menu/menu%d.ogg" % n, "music/menu%d.ogg" % n, 2, MUSIC_QUALITY, MUSIC_RATE))
	jobs.append(("minecraft/sounds/random/click.ogg", "sounds/click.ogg", 1, SFX_QUALITY, SFX_RATE))
	for record in RECORDS:
		jobs.append(("minecraft/sounds/records/%s.ogg" % record, "music/records/%s.ogg" % record, 2, MUSIC_QUALITY, MUSIC_RATE))
	return jobs + build_mob_sound_jobs(assets, objects) + build_random_sound_jobs(objects)


def longest(rel):
	"""Seconds kept of a clip, None for all of it: only the longest of the mobs, such as the dragon's death, are cut."""
	return 4 if rel.startswith("sounds/mob/") and not rel.startswith("sounds/mob/firework/") else None


def transcode(src, dst, channels, quality, rate, limit=None):
	subprocess.run([
		"ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
		"-i", src,] + (["-t", str(limit)] if limit else []) + [ "-vn", "-map_metadata", "-1",
		"-ac", str(channels), "-ar", str(rate),
		"-c:a", "libvorbis", "-q:a", str(quality), dst,
	], check=True)


def main():
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("--out", required=True, help="output folder, outside this repository")
	parser.add_argument("--assets", help="assets folder with indexes/ and objects/ (auto-detected if omitted)")
	parser.add_argument("--index", default="1.7.10", help="asset index name (default 1.7.10)")
	parser.add_argument("--sfx-only", action="store_true", help="skip the music tracks")
	parser.add_argument("--mobs-only", action="store_true", help="stage only the implemented mobs' ambient/hurt/death clips")
	args = parser.parse_args()

	out = os.path.abspath(args.out)
	release = os.path.join(REPO, "handoff", "release") # git-ignored: the folder make builds the SD card into
	if os.path.commonpath([REPO, out]) == REPO and os.path.commonpath([release, out]) != release:
		sys.exit("Refusing to write Mojang audio inside the repository. Choose an --out folder outside it.")
	if not shutil.which("ffmpeg"):
		sys.exit("ffmpeg not found on PATH.")

	assets = find_assets(args.assets)
	with open(os.path.join(assets, "indexes", args.index + ".json"), encoding="utf-8") as f:
		objects = json.load(f)["objects"]

	jobs = build_jobs(assets, objects, args.mobs_only)
	if args.sfx_only: jobs = [j for j in jobs if not j[1].startswith("music/")]
	work = []
	missing = []
	for key, rel, channels, quality, rate in jobs:
		if key not in objects:
			missing.append(key)
			continue
		digest = objects[key]["hash"]
		src = os.path.join(assets, "objects", digest[:2], digest)
		dst = os.path.join(out, rel)
		os.makedirs(os.path.dirname(dst), exist_ok=True)
		work.append((src, dst, channels, quality, rate, longest(rel)))

	with ThreadPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
		done = len(list(pool.map(lambda job: transcode(*job), work)))

	for key in missing:
		print("missing in index: %s" % key)
	print("staged %d files into %s" % (done, out))
	if done == 0:
		sys.exit(1)


if __name__ == "__main__":
	main()
