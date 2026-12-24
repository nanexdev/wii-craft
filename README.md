# Wii Blocks

Minecraft 1.7.10 rebuilt for the Nintendo Wii, as native homebrew: survival and creative, the Nether, the End, redstone, villages, mobs and bosses. It is a fan project, still being tested, and needs your own copy of Minecraft.

![Mesa cliffs behind a lake](docs/screenshots/mesa.jpg)

## Play it

You need:

- a Wii with the [Homebrew Channel](https://wii.hacks.guide/) and an SD card (FAT32, 150 MB free)
- Minecraft Java Edition on your computer, with version **1.7.10** started at least once (in the launcher: Installations, New installation, release 1.7.10, Play)

There is nothing to install:

1. **[Download Wii-Blocks-Installer.html](https://github.com/nanexdev/wii-craft/releases/latest/download/Wii-Blocks-Installer.html)** and open it. It is a page that runs in your browser.
2. Choose your Minecraft folder. The page tells you where it is. It takes the art, sounds and music it needs from there, which takes a few minutes. Nothing leaves your computer.
3. Save the zip and unzip it onto the SD card, so that the folders `apps` and `wii-blocks` are at the top of the card.
4. Put the card in the Wii and start Wii Blocks from the Homebrew Channel.

To update, do the same with the new installer and let it replace the old files. Your worlds stay. Back up `wii-blocks` now and then all the same: this is a test version.

**If something is wrong**

- *"Minecraft 1.7.10 is not in there"*: start 1.7.10 once in the launcher, then choose the folder again. With Prism or MultiMC choose the launcher's own folder, not an instance.
- *No sound*: the page was given only the jar, or 1.7.10 was never started. Sounds are in Minecraft's `assets` folder.
- *The game says files are missing*: the zip was unzipped into a folder of its own. Move `apps` and `wii-blocks` to the top of the card.
- *Found a bug?* [Tell us here](https://github.com/nanexdev/wii-craft/issues), with a photo of the screen if you can.

**In the Dolphin emulator**: unzip into Dolphin's `Load/WiiSDSync` folder, turn on the SD card and press "Convert Folder to File Now" in Config, Wii. Then open `apps/wii-blocks/boot.dol`.

## Screenshots

Taken in Dolphin at twice the Wii's resolution, with View Distance 6 and Distant Land 24. The numbers are world seeds: type one in when creating a world to go there. The picture above is seed 147, at x -105, z 516.

| | |
|---|---|
| ![The main menu](docs/screenshots/main-menu.jpg)<br>Main menu | ![A villager and a house, in survival](docs/screenshots/survival.jpg)<br>Survival in a savanna village, seed 1141 |
| ![Zombies and a spider at sunset](docs/screenshots/monsters.jpg)<br>Monsters at sunset, seed 1109 | ![Farm animals in a meadow](docs/screenshots/animals.jpg)<br>Animals on the plains, seed 41 |
| ![The player from behind, in armour](docs/screenshots/third-person.jpg)<br>Third person view, seed 1159 | ![The inventory screen](docs/screenshots/inventory.jpg)<br>Inventory |
| ![A village from above](docs/screenshots/village.jpg)<br>Village from above, seed 1141, x 104, z -456 | ![A desert temple](docs/screenshots/desert-temple.jpg)<br>Desert temple, seed 119, x 24, z -328 |
| ![Ice spikes on a snowy cliff](docs/screenshots/ice-spikes.jpg)<br>Ice spikes, seed 1189, near x 0, z 0 | ![Steep mountains](docs/screenshots/extreme-hills.jpg)<br>Extreme hills, seed 241, near x 0, z 0 |
| ![A jungle with rivers](docs/screenshots/jungle.jpg)<br>Jungle, seed 1107, x -340, z 266 | ![Giant mushrooms by a lagoon](docs/screenshots/mushroom-island.jpg)<br>Mushroom island, seed 9260, near x 0, z 0 |
| ![Lava falls over a lava sea](docs/screenshots/nether.jpg)<br>The Nether, seed 147 | ![The dragon healed by a crystal](docs/screenshots/ender-dragon.jpg)<br>The Ender Dragon, healing from a crystal |

## Controls

The same lists are in the game: Controls, on the title and pause menus. Both controllers work side by side.

| | GameCube controller | Wii Remote and Nunchuk |
|---|---|---|
| Move | left stick | Nunchuk stick |
| Look | C-stick | D-pad |
| Jump, select in menus | A | 2 or Nunchuk C to jump, A to select |
| Fly (creative) | A twice | 2 twice |
| Sneak, climb or fly down | B | Nunchuk Z |
| Back, close a screen | B | B |
| Destroy, attack | R (a light press is enough) | A |
| Place, use (hold to go on) | L (a light press is enough) | B |
| Hotbar | D-pad left and right, X for the next | 1 for the next |
| Inventory | Y | Minus |
| Change the view | D-pad up | |
| In a screen: place one, take half | X | 1 |
| In a screen: quick move | Z | Nunchuk Z |
| In a screen: drop the stack | hold Start (a tap pauses) | Plus |
| Pause | Start | Home |

- Creative inventory: L and R (Nunchuk C and 2) change the tab. A takes one and adds one more; X (1) with a stack in hand takes one off, and does nothing with an empty hand; Z takes a full stack. Moving past the edge of the list scrolls it. Search opens the keyboard. Z on Destroy Item empties the inventory.
- Options, Camera: Turn Speed and Up/Down Speed, 20% to 250% each. Both start at 100%, 240 degrees a second at full push.
- Options, Camera: Distant Land, off or 8 to 24 chunks, 16 at first (the End stops at 12, the Nether has none). Land beyond the chunks is drawn from a simpler model, coarser the further it is, and is only there to look at.
- Options, Camera: View Distance, how far the real chunks go: 4, 5 or 6 chunks, 4 at first. Land past five chunks is drawn but not simulated. The fog moves in by itself when frames run long. The Nether stays at 4.
- The button that closes a screen does nothing in the world until it is let go, so B does not leave the player sneaking.
- Holding the use button repeats placing, sowing, bone meal, hoeing, feeding, shearing, dyeing and throwing snowballs, eggs and bottles o' enchanting.

Aim at a block to outline it. The debug panel is camera-facing GX geometry toggled from Pause menu, Options (Debug Overlay); it shows coordinates, look angles, FPS, CPU frame-budget use, RAM use (MEM1 and MEM2), and the current target. Five to seven chunks each way, by the View Distance, are kept loaded around the player; unloaded chunks regenerate from the same world-coordinate noise, and block edits are kept in memory until the world is saved.

Worlds: each new world gets a random seed, shown in the debug panel. Saves are written to `sd:/wii-blocks/world_<seed>.wbw` and hold the seed, player position, look angles, selected block, and all block edits; terrain is regenerated from the seed on load. The Nether of a world is a second file beside it, `world_<seed>.nbw`, and the End a third, `world_<seed>.ebw`; copy or back up all of them together. Leaving a world to the title menu saves it automatically. Worlds saved by earlier builds (version 1) load with survival and normal defaults. The SD card is read with libfat; without one, worlds are not saved.

Mob ambient, hurt, death, and species-specific step sounds use the local Minecraft 1.7.10 audio index. Stage them with `python3 tools/prepare_sounds.py --mobs-only --out /tmp/wii-blocks-audio`, then copy `/tmp/wii-blocks-audio/sounds/mob` into `sd:/wii-blocks/sounds/`. The command auto-detects the PrismLauncher 1.7.10 asset index; pass `--assets DIR` if it is elsewhere. Mobs without a vanilla step override use the block's step sound.

Sound Settings is available from Options. It exposes the Minecraft sound categories Master, Music, Records, Weather, Blocks, Hostile Entities, Neutral Entities, Players, and Ambient; use left/right to adjust a selected level. Volume values are saved in `sd:/wii-blocks/options.cfg`, and older options files keep 100% defaults.

Grass top/side, dirt, and stone use the 16x16 PNGs in `textures/blocks`. The build script tints the grayscale grass top and tints/composites `grass_side_overlay.png` over `dirt.png`; it does not use the precombined `grass_side.png`. The Makefile converts the resulting atlas to a compact RGB5A3 TPL; the Wii loads it once and GX samples it on the GPU. PNG processing and CPU-side pixel arrays are not used at runtime.

The world uses 96-block-tall chunks and generates terrain from global coordinates, so neighboring chunk edges line up. Each chunk is split into 16 column slices, and each slice's exposed-face geometry is cached in its own GX display list. Terrain generation and slice meshing run from a per-frame time budget (2 ms, rising to 5 ms with the frame's spare time) so chunk loads and block edits spread across frames instead of stalling one frame; a block edit only rebuilds the slices it touches. Chunks appear once their slices are all built. Chunk borders are checked against neighboring chunks, so seams do not produce hidden or duplicated faces. Jump and gravity use a Minecraft-like trajectory scaled for the display refresh.

When chunks load or unload, mesh updates for already-visible neighbors are coalesced for 500 ms before becoming eligible for rebuilding. Borders and lighting can temporarily lag during streaming; block and fluid edits still mark their affected slices immediately.

The 3D view follows the Wii display setting. To tune the projection independently for either mode, adjust `ASPECT_4_3` and `ASPECT_16_9` near the top of `source/common.h`; the camera-facing debug panel uses the same selected value.

## Build

Only for working on the code. The game's art and sounds are not in this repository: the build expects them in `textures/`, taken from the `assets/minecraft/textures` folder of your own 1.7.10 jar, so a fresh clone does not build without them.

Install devkitPro's Wii development tools and Python 3 with Pillow, then run `make`. The resulting `wii-blocks.dol` can be launched with a homebrew loader or sent with `make run` and `wiiload`. `python3 tools/installer/build.py` packs the installer page.

## Streaming Benchmark

Use the same Wii, display mode, game build settings, and world seed for each run. Create a fresh creative world with a typed seed and wait for the initial loading to finish. Enable the debug panel, fly to a consistent height, face south (positive Z), and fly straight forward at the same speed for 60 seconds. Record the starting and ending coordinates, FPS, and several readings of the stage timings and new-chunk rate while moving. Repeat from a fresh world with the same seed when comparing builds; loading an existing save may resume at a different location.

The debug panel shows `GEN MS/S`: CPU milliseconds spent per second in budgeted world-job steps, grouped as prefetch (P), terrain (T), carve (C), decorate (D), light (L), and mesh (M). Remeshing already-visible chunks (R) is part of M. These values exclude scheduler overhead and the unbudgeted initial spawn load and use the most recent roughly one-second window. `NEW CHUNKS/S` counts chunks becoming drawable for the first time after each load, not subsequent remeshes; a chunk unloaded and later reloaded counts again. Its rate uses a five-second window, reset on returning to gameplay. `STEP MAX` and the other maximum timings are peaks since launch, not averages.

## License

[PolyForm Noncommercial 1.0.0](LICENSE.md). You may use, change and share this code for any noncommercial purpose, as long as you pass on the license and keep the credit line at its top. Selling it or using it commercially is not allowed.

`third_party/stb_vorbis.c` by Sean Barrett keeps its own license (MIT or public domain). The installer page also contains libogg and libvorbis by the Xiph.Org Foundation ([their licenses](tools/installer/licenses.txt)). Minecraft, its art and its sounds belong to Mojang and are not covered. This is an unofficial fan project, not affiliated with Mojang or Microsoft.
