# Wii Blocks

A small native Wii homebrew prototype written in C with devkitPPC and libogc. It has a streaming voxel world made from 16x96x16 chunks, deterministic layered-noise terrain around a sea level at y=48, first-person movement, jumping, gravity, and block-based collision.

## Build

The game's art and sounds are not in this repository. The build expects them in `textures/`, taken from your own copy of Minecraft 1.7.10 and the Legacy4J mod, so a fresh clone does not build without them.

Install devkitPro's Wii development tools and Python 3 with Pillow, then run:

```sh
make
```

The resulting `wii-blocks.dol` can be launched with a homebrew loader or transferred with `make run` and `wiiload`.

## Controls

- Nunchuk stick: move
- Wii Remote D-pad left/right: turn left/right
- Wii Remote D-pad up/down: look up/down
- Wii Remote A: destroy the targeted block
- Wii Remote B: place the selected block
- Wii Remote 1: cycle grass, dirt, and stone
- Wii Remote 2 or Nunchuk C: jump
- Wii Remote Plus: no in-game action (debug overlay is under Pause menu, Options)
- Wii Remote Minus: save the current world
- Wii Remote Home: open the pause menu (Home again, or Resume, returns to the world)
- GameCube controller: left stick move, C-stick look, A jump, B sneak and climb down (back in menus), X inventory, Y switch item (held, D-pad left/right steps either way and up changes the view), Z quick move in the inventory, R destroy the targeted block, L place the selected block, Start open the pause menu
- GameCube save: use Save World in the pause menu (no Minus equivalent)
- Controls (title and pause menus): Wii Remote and GameCube tabs showing the button layout
- Options (title and pause menus): placeholder, shows "Not available yet"
- Pause menu: Save World, Save and Quit, or Resume; B goes back
- Title menu: Up/down D-pad to choose, A to select; Singleplayer opens the world list
- World list: A plays the selected world, Create New World opens the creation menu
- Create World menu: seed (random or typed digits), game mode, and difficulty; A creates the world. Game mode and difficulty are stored with the world but not applied yet

Aim at a block to outline it. A destroys it and B places the selected block in the adjacent empty cell. The debug panel is camera-facing GX geometry toggled from Pause menu, Options (Debug Overlay); it shows coordinates, look angles, FPS, CPU frame-budget use, RAM use (MEM1 and MEM2), and the current target. Nine chunks across (radius 4) are kept loaded around the player; unloaded chunks regenerate from the same world-coordinate noise, and block edits are kept in memory until the world is saved.

Worlds: each new world gets a random seed, shown in the debug panel. Saves are written to `sd:/wii-blocks/world_<seed>.wbw` and hold the seed, player position, look angles, selected block, and all block edits; terrain is regenerated from the seed on load. Leaving a world to the title menu saves it automatically. Worlds saved by earlier builds (version 1) load with survival and normal defaults. The SD card is read with libfat; without one, worlds are not saved. Save and load have not been verified on hardware yet, and Home may be intercepted by the Wii system menu.

Mob ambient, hurt, death, and species-specific step sounds use the local Minecraft 1.7.10 audio index. Stage them with `python3 tools/prepare_sounds.py --mobs-only --out /tmp/wii-blocks-audio`, then copy `/tmp/wii-blocks-audio/sounds/mob` into `sd:/wii-blocks/sounds/`. The command auto-detects the PrismLauncher 1.7.10 asset index; pass `--assets DIR` if it is elsewhere. Mobs without a vanilla step override use the block's step sound.

Sound Settings is available from Options. It exposes the Minecraft sound categories Master, Music, Records, Weather, Blocks, Hostile Entities, Neutral Entities, Players, and Ambient; use left/right to adjust a selected level. Volume values are saved in `sd:/wii-blocks/options.cfg`, and older options files keep 100% defaults.

Grass top/side, dirt, and stone use the 16x16 PNGs in `textures/blocks`. The build script tints the grayscale grass top and tints/composites `grass_side_overlay.png` over `dirt.png`; it does not use the precombined `grass_side.png`. The Makefile converts the resulting atlas to a compact RGB5A3 TPL; the Wii loads it once and GX samples it on the GPU. PNG processing and CPU-side pixel arrays are not used at runtime.

The world uses 96-block-tall chunks and generates terrain from global coordinates, so neighboring chunk edges line up. Each chunk is split into 16 column slices, and each slice's exposed-face geometry is cached in its own GX display list. Terrain generation and slice meshing run from a per-frame time budget (2 ms, rising to 5 ms with the frame's spare time) so chunk loads and block edits spread across frames instead of stalling one frame; a block edit only rebuilds the slices it touches. Chunks appear once their slices are all built. Chunk borders are checked against neighboring chunks, so seams do not produce hidden or duplicated faces. Jump and gravity use a Minecraft-like trajectory scaled for the display refresh.

When chunks load or unload, mesh updates for already-visible neighbors are coalesced for 500 ms before becoming eligible for rebuilding. Borders and lighting can temporarily lag during streaming; block and fluid edits still mark their affected slices immediately.

The 3D view follows the Wii display setting. To tune the projection independently for either mode, adjust `ASPECT_4_3` and `ASPECT_16_9` near the top of `source/common.h`; the camera-facing debug panel uses the same selected value.

## Streaming Benchmark

Use the same Wii, display mode, game build settings, and world seed for each run. Create a fresh creative world with a typed seed and wait for the initial loading to finish. Enable the debug panel, fly to a consistent height, face south (positive Z), and fly straight forward at the same speed for 60 seconds. Record the starting and ending coordinates, FPS, and several readings of the stage timings and new-chunk rate while moving. Repeat from a fresh world with the same seed when comparing builds; loading an existing save may resume at a different location.

The debug panel shows `GEN MS/S`: CPU milliseconds spent per second in budgeted world-job steps, grouped as prefetch (P), terrain (T), carve (C), decorate (D), light (L), and mesh (M). Remeshing already-visible chunks (R) is part of M. These values exclude scheduler overhead and the unbudgeted initial spawn load and use the most recent roughly one-second window. `NEW CHUNKS/S` counts chunks becoming drawable for the first time after each load, not subsequent remeshes; a chunk unloaded and later reloaded counts again. Its rate uses a five-second window, reset on returning to gameplay. `STEP MAX` and the other maximum timings are peaks since launch, not averages.