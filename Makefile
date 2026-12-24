.SUFFIXES:

ifeq ($(strip $(DEVKITPPC)),)
$(error Please set DEVKITPPC to your devkitPPC installation)
endif

include $(DEVKITPPC)/wii_rules

.DEFAULT_GOAL := all

TARGET := wii-blocks
BUILD := build

CFLAGS := -g -O2 -Wall -ffp-contract=off $(MACHDEP) -I$(LIBOGC_INC) -I.
LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(TARGET).map
LIBS := -lfat -lwiiuse -lbte -lasnd -logc -lm
LIBPATHS := -L$(LIBOGC_LIB)

.PHONY: all clean run assets release
all: release

# every build ends in the one distribution folder, handoff/release (see tools/package/release.sh)
release: $(TARGET).dol assets
	@sh tools/package/release.sh

$(BUILD):
	@mkdir -p $@

SOURCES := $(wildcard source/*.c)
OBJECTS := $(patsubst source/%.c,$(BUILD)/%.o,$(SOURCES))
THIRD_PARTY_OBJECTS := $(BUILD)/stb_vorbis.o
TPL_HEADERS := font_widths.h

$(BUILD)/%.o: source/%.c $(TPL_HEADERS) | $(BUILD)
	$(CC) $(CFLAGS) -MMD -MP -c "$<" -o "$@"

$(BUILD)/stb_vorbis.o: third_party/stb_vorbis.c | $(BUILD)
	$(CC) $(CFLAGS) -c "$<" -o "$@"

ATLAS_TEXTURES := $(addprefix textures/blocks/,pumpkin_face_off.png cauldron_water.png end_portal.png pumpkin_stem_connected.png melon_stem_connected.png dirt.png stone.png sand.png coal_ore.png iron_ore.png gold_ore.png diamond_ore.png redstone_ore.png lapis_ore.png log_oak.png log_oak_top.png flower_rose.png flower_dandelion.png snow.png bedrock.png gravel.png clay.png sandstone_top.png sandstone_normal.png sandstone_bottom.png red_sand.png cactus_top.png cactus_side.png cactus_bottom.png pumpkin_top.png pumpkin_side.png melon_top.png melon_side.png ice.png ice_packed.png grass_side_snowed.png mycelium_top.png mycelium_side.png dirt_podzol_top.png dirt_podzol_side.png cobblestone.png hardened_clay.png log_birch.png log_birch_top.png log_spruce.png log_spruce_top.png log_jungle.png log_jungle_top.png log_acacia.png log_acacia_top.png log_big_oak.png log_big_oak_top.png leaves_oak_opaque.png leaves_birch_opaque.png leaves_spruce_opaque.png leaves_jungle_opaque.png leaves_acacia_opaque.png leaves_big_oak_opaque.png deadbush.png mushroom_red.png mushroom_brown.png reeds.png torch_on.png ladder.png sponge.png lapis_block.png sandstone_smooth.png sandstone_carved.png gold_block.png iron_block.png brick.png tnt_top.png tnt_side.png tnt_bottom.png bookshelf.png planks_oak.png cobblestone_mossy.png obsidian.png mob_spawner.png jukebox_top.png jukebox_side.png netherrack.png soul_sand.png glowstone.png nether_brick.png end_stone.png redstone_lamp_off.png redstone_lamp_on.png emerald_ore.png emerald_block.png redstone_block.png quartz_block_top.png quartz_block_side.png quartz_block_bottom.png quartz_ore.png coal_block.png diamond_block.png hay_block_top.png hay_block_side.png noteblock.png stonebrick.png stonebrick_mossy.png stonebrick_cracked.png stonebrick_carved.png wool_colored_white.png wool_colored_orange.png wool_colored_magenta.png wool_colored_light_blue.png wool_colored_yellow.png wool_colored_lime.png wool_colored_pink.png wool_colored_gray.png wool_colored_silver.png wool_colored_cyan.png wool_colored_purple.png wool_colored_blue.png wool_colored_brown.png wool_colored_green.png wool_colored_red.png wool_colored_black.png hardened_clay_stained_white.png hardened_clay_stained_orange.png hardened_clay_stained_magenta.png hardened_clay_stained_light_blue.png hardened_clay_stained_yellow.png hardened_clay_stained_lime.png hardened_clay_stained_pink.png hardened_clay_stained_gray.png hardened_clay_stained_silver.png hardened_clay_stained_cyan.png hardened_clay_stained_purple.png hardened_clay_stained_blue.png hardened_clay_stained_brown.png hardened_clay_stained_green.png hardened_clay_stained_red.png hardened_clay_stained_black.png planks_spruce.png planks_birch.png planks_jungle.png planks_acacia.png planks_big_oak.png sapling_oak.png sapling_spruce.png sapling_birch.png sapling_jungle.png sapling_roofed_oak.png flower_blue_orchid.png flower_allium.png flower_houstonia.png flower_tulip_red.png flower_tulip_orange.png flower_tulip_white.png flower_tulip_pink.png flower_oxeye_daisy.png door_wood_lower.png door_wood_upper.png anvil_base.png anvil_top_damaged_0.png stone_slab_top.png stone_slab_side.png crafting_table_top.png crafting_table_side.png crafting_table_front.png furnace_top.png furnace_side.png furnace_front_off.png furnace_front_on.png farmland_dry.png farmland_wet.png wheat_stage_0.png wheat_stage_1.png wheat_stage_2.png wheat_stage_3.png wheat_stage_4.png wheat_stage_5.png wheat_stage_6.png wheat_stage_7.png carrots_stage_0.png carrots_stage_1.png carrots_stage_2.png carrots_stage_3.png potatoes_stage_0.png potatoes_stage_1.png potatoes_stage_2.png potatoes_stage_3.png chest_top.png chest_side.png chest_front.png bed_feet_top.png bed_head_top.png bed_feet_top_pz.png bed_feet_top_nz.png bed_head_top_pz.png bed_head_top_nz.png bed_feet_side.png bed_head_side.png bed_feet_end.png bed_head_end.png bed_empty.png chest_inner.png chest_latch.png chest_back.png chest_bottom.png chest_lid_inner.png pumpkin_stem_disconnected.png melon_stem_disconnected.png endframe_top.png endframe_side.png endframe_eye.png end_portal.png beacon.png)

$(BUILD)/block_atlas.png: tools/prepare_block_atlas.py $(ATLAS_TEXTURES) | $(BUILD)
	python3 "$<" "$@"

$(BUILD)/grass_tint.png $(BUILD)/water_strip.png $(BUILD)/lava_strip.png &: tools/prepare_tint_textures.py textures/blocks/reeds.png textures/blocks/grass_top.png textures/blocks/grass_side_overlay.png textures/blocks/water_still.png textures/blocks/lava_still.png textures/blocks/tallgrass.png textures/blocks/fern.png textures/blocks/leaves_oak_opaque.png textures/blocks/leaves_jungle_opaque.png textures/blocks/leaves_acacia_opaque.png textures/blocks/leaves_big_oak_opaque.png textures/blocks/vine.png textures/blocks/waterlily.png textures/blocks/mob_spawner.png | $(BUILD)
	python3 "$<" "$(BUILD)"

$(BUILD)/sky_sprites.png: tools/prepare_sky_textures.py textures/environment/sun.png textures/environment/moon_phases.png | $(BUILD)
	python3 "$<" "$@"

block_tiles.tpl: $(BUILD)/block_atlas.png
	gxtexconv -i "$<" -o "$@" colfmt=5

tint_tiles.tpl: $(BUILD)/grass_tint.png
	gxtexconv -i "$<" -o "$@" colfmt=5

water_strip.tpl: $(BUILD)/water_strip.png
	gxtexconv -i "$<" -o "$@" colfmt=6

lava_strip.tpl: $(BUILD)/lava_strip.png
	gxtexconv -i "$<" -o "$@" colfmt=14

sky_sprites.tpl: $(BUILD)/sky_sprites.png
	gxtexconv -i "$<" -o "$@" colfmt=5

$(BUILD)/cloud_tile.png: tools/prepare_cloud_texture.py textures/environment/clouds.png | $(BUILD)
	python3 "$<" "$@"

cloud_tile.tpl: $(BUILD)/cloud_tile.png
	gxtexconv -i "$<" -o "$@" colfmt=5

# Block-break crack stages stacked into one 16x160 sheet. Stage n covers V from n/10 to (n+1)/10.
$(BUILD)/destroy_stages.png: tools/prepare_destroy_stages.py $(foreach i,0 1 2 3 4 5 6 7 8 9,textures/blocks/destroy_stage_$(i).png) | $(BUILD)
	python3 "$<" "$@"

destroy_stages.tpl: $(BUILD)/destroy_stages.png
	gxtexconv -i "$<" -o "$@" colfmt=5

# Vanilla font sheet, 16x16 glyph cells of 8x8 pixels. IA4 keeps the glyph alpha at 1 byte per pixel.
font.tpl: textures/font/ascii.png
	gxtexconv -i "$<" -o "$@" colfmt=2

font_widths.h: tools/prepare_font_widths.py textures/font/ascii.png
	python3 "$<" textures/font/ascii.png "$@"

# Vanilla HUD sheets, embedded and kept in RAM for the whole game. icons.png holds hearts and food, widgets.png the hotbar.
hud_icons.tpl: textures/gui/icons.png
	gxtexconv -i "$<" -o "$@" colfmt=5

hud_widgets.tpl: textures/gui/widgets.png
	gxtexconv -i "$<" -o "$@" colfmt=5

# Menu art: logo, button sheet, panorama cube atlas, and the dirt tile. These are embedded in the DOL and copied to RAM only while a menu is open.
$(BUILD)/menu_logo.png $(BUILD)/menu_widgets.png $(BUILD)/menu_panorama.png $(BUILD)/menu_options.png $(BUILD)/menu_controls_wii.png $(BUILD)/menu_controls_gc.png &: tools/prepare_menu_textures.py textures/gui/title/minecraft.png textures/gui/widgets.png textures/gui/options_background.png textures/gui/title/background/panorama_0.png textures/gui/title/background/panorama_1.png textures/gui/title/background/panorama_2.png textures/gui/title/background/panorama_3.png textures/gui/title/background/panorama_4.png textures/gui/title/background/panorama_5.png textures/wii_nunchuck.png textures/GameCube_controller.png | $(BUILD)
	python3 "$<" "$(BUILD)"

menu_logo.tpl: $(BUILD)/menu_logo.png
	gxtexconv -i "$<" -o "$@" colfmt=5

menu_widgets.tpl: $(BUILD)/menu_widgets.png
	gxtexconv -i "$<" -o "$@" colfmt=5

menu_panorama.tpl: $(BUILD)/menu_panorama.png
	gxtexconv -i "$<" -o "$@" colfmt=4

menu_options.tpl: $(BUILD)/menu_options.png
	gxtexconv -i "$<" -o "$@" colfmt=4

menu_controls_wii.tpl: $(BUILD)/menu_controls_wii.png
	gxtexconv -i "$<" -o "$@" colfmt=5

menu_controls_gc.tpl: $(BUILD)/menu_controls_gc.png
	gxtexconv -i "$<" -o "$@" colfmt=5

# Non-block item icons packed into one 16x16-tile sheet, in item_list.h order.
SPAWN_EGG_TEXTURES := textures/items/spawn_egg_zombie_pigman.png textures/items/spawn_egg_squid.png textures/items/spawn_egg_mooshroom.png textures/items/spawn_egg_bat.png textures/items/spawn_egg_slime.png textures/items/spawn_egg_magma_cube.png textures/items/spawn_egg_ghast.png textures/items/spawn_egg_blaze.png textures/items/spawn_egg_villager.png textures/items/spawn_egg_horse.png textures/items/spawn_egg_wolf.png textures/items/spawn_egg_ocelot.png textures/items/spawn_egg_enderman.png textures/items/spawn_egg_cave_spider.png textures/items/spawn_egg_silverfish.png textures/items/spawn_egg_witch.png textures/items/spawn_egg_giant.png textures/items/spawn_egg_wither.png textures/items/spawn_egg_ender_dragon.png textures/items/spawn_egg_ender_crystal.png textures/items/spawn_egg_wither_skeleton.png textures/items/spawn_egg_skeleton_horse.png textures/items/spawn_egg_zombie_horse.png

$(SPAWN_EGG_TEXTURES) &: tools/prepare_spawn_egg_textures.py textures/items/spawn_egg.png textures/items/spawn_egg_overlay.png
	python3 "$<"

$(BUILD)/item_atlas.png: tools/prepare_item_atlas.py source/item_list.h $(wildcard textures/items/*.png) $(SPAWN_EGG_TEXTURES) | $(BUILD)
	python3 "$<" "$@"

items.tpl: $(BUILD)/item_atlas.png
	gxtexconv -i "$<" -o "$@" colfmt=5

# The creative inventory's panels and tabs on one sheet.
CREATIVE_UI := textures/gui/container/creative_inventory
$(BUILD)/creative_ui.png: tools/prepare_creative_ui.py $(CREATIVE_UI)/tabs.png $(CREATIVE_UI)/tab_items.png $(CREATIVE_UI)/tab_item_search.png $(CREATIVE_UI)/tab_inventory.png | $(BUILD)
	python3 "$<" $(CREATIVE_UI) "$@"

creative_ui.tpl: $(BUILD)/creative_ui.png
	gxtexconv -i "$<" -o "$@" colfmt=5

# Vanilla container screens (inventory, crafting table, furnace, chest) packed by tools/prepare_container_ui.py.
$(BUILD)/container_ui.png: tools/prepare_container_ui.py textures/gui/container/inventory.png textures/gui/container/crafting_table.png textures/gui/container/furnace.png textures/gui/container/generic_54.png textures/gui/container/enchanting_table.png textures/gui/container/anvil.png textures/gui/container/brewing_stand.png textures/gui/container/horse.png textures/gui/container/villager.png textures/font/ascii_sga.png $(addprefix textures/items/empty_armor_slot_,helmet.png chestplate.png leggings.png boots.png) | $(BUILD)
	python3 "$<" "$@"

$(BUILD)/painting.png: tools/prepare_painting_sheet.py textures/painting/paintings_kristoffer_zetterstrand.png textures/blocks/planks_oak.png textures/blocks/itemframe_background.png | $(BUILD)
	python3 "$<" "$@"

painting.tpl: $(BUILD)/painting.png
	gxtexconv -i "$<" -o "$@" colfmt=5

$(BUILD)/armor.png: tools/prepare_armor_sheet.py $(wildcard textures/models/armor/*.png) | $(BUILD)
	python3 "$<" "$@"

armor.tpl: $(BUILD)/armor.png
	gxtexconv -i "$<" -o "$@" colfmt=5

container_ui.tpl: $(BUILD)/container_ui.png
	gxtexconv -i "$<" -o "$@" colfmt=5

# Player skin (classic 64x32 layout) used by the first-person arm.
skin.tpl: textures/entity/steve.png
	gxtexconv -i "$<" -o "$@" colfmt=5

# Mob sheets (classic 64x32 layouts; sheep_fur is the wool overlay). Loaded from the SD card at startup.
mob_pig_saddle.tpl: textures/entity/pig/pig_saddle.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_pig.tpl: textures/entity/pig/pig.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_cow.tpl: textures/entity/cow/cow.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_sheep.tpl: textures/entity/sheep/sheep.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_sheep_fur.tpl: textures/entity/sheep/sheep_fur.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_chicken.tpl: textures/entity/chicken.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_zombie.tpl: textures/entity/zombie/zombie.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_skeleton.tpl: textures/entity/skeleton/skeleton.png
	gxtexconv -i "$<" -o "$@" colfmt=5

sign.tpl: textures/entity/sign.png
	gxtexconv -i "$<" -o "$@" colfmt=5

rain.tpl: textures/environment/rain.png
	gxtexconv -i "$<" -o "$@" colfmt=5

snow.tpl: textures/environment/snow.png
	gxtexconv -i "$<" -o "$@" colfmt=5

boat.tpl: textures/entity/boat.png
	gxtexconv -i "$<" -o "$@" colfmt=5

minecart.tpl: textures/entity/minecart.png
	gxtexconv -i "$<" -o "$@" colfmt=5

arrow.tpl: textures/entity/arrow.png
	gxtexconv -i "$<" -o "$@" colfmt=5

$(BUILD)/fire_strip.png: tools/prepare_fire_strip.py textures/blocks/fire_layer_0.png textures/blocks/fire_layer_1.png | $(BUILD)
	python3 "$<" "$@"

fire_strip.tpl: $(BUILD)/fire_strip.png
	gxtexconv -i "$<" -o "$@" colfmt=5

$(BUILD)/portal_strip.png: tools/prepare_portal_strip.py textures/blocks/portal.png | $(BUILD)
	python3 "$<" "$@"

portal_strip.tpl: $(BUILD)/portal_strip.png
	gxtexconv -i "$<" -o "$@" colfmt=5

xp_orb.tpl: textures/entity/experience_orb.png
	gxtexconv -i "$<" -o "$@" colfmt=5

achievement.tpl: textures/gui/achievement/achievement_background.png
	gxtexconv -i "$<" -o "$@" colfmt=5

end_sky.tpl: textures/environment/end_sky.png
	gxtexconv -i "$<" -o "$@" colfmt=4

end_portal.tpl: textures/entity/end_portal.png | $(BUILD)
	python3 -c "from PIL import Image; import sys; Image.open(sys.argv[1]).convert('RGB').save(sys.argv[2])" "$<" "$(BUILD)/end_portal.png"
	gxtexconv -i "$(BUILD)/end_portal.png" -o "$@" colfmt=14

glint.tpl: textures/misc/enchanted_item_glint.png
	gxtexconv -i "$<" -o "$@" colfmt=1

underwater.tpl: textures/misc/underwater.png
	gxtexconv -i "$<" -o "$@" colfmt=5

beacon_beam.tpl: textures/entity/beacon_beam.png
	gxtexconv -i "$<" -o "$@" colfmt=5

enchant_book.tpl: textures/entity/enchanting_table_book.png
	gxtexconv -i "$<" -o "$@" colfmt=5

beacon_ui.tpl: textures/gui/container/beacon.png
	gxtexconv -i "$<" -o "$@" colfmt=5

pumpkinblur.tpl: textures/misc/pumpkinblur.png
	gxtexconv -i "$<" -o "$@" colfmt=5

shadow.tpl: textures/misc/shadow.png
	gxtexconv -i "$<" -o "$@" colfmt=5

explosion.tpl: textures/entity/explosion.png
	gxtexconv -i "$<" -o "$@" colfmt=5

particles.tpl: textures/particle/particles.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_creeper.tpl: textures/entity/creeper/creeper.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_spider.tpl: textures/entity/spider/spider.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_cave_spider.tpl: textures/entity/spider/cave_spider.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_spider_eyes.tpl: textures/entity/spider_eyes.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_silverfish.tpl: textures/entity/silverfish.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_wolf.tpl: textures/entity/wolf/wolf.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_ocelot.tpl: textures/entity/cat/ocelot.png
	gxtexconv -i "$<" -o "$@" colfmt=5

# Pets and horse armour. The vanilla sheets are converted to plain RGBA first, as some are paletted.
PET_TPLS := mob_wolf_tame.tpl mob_wolf_angry.tpl mob_wolf_collar.tpl mob_cat_black.tpl mob_cat_red.tpl mob_cat_siamese.tpl mob_barding_iron.tpl mob_barding_gold.tpl mob_barding_diamond.tpl mob_donkey.tpl mob_mule.tpl mob_undead_zombie.tpl mob_undead_skeleton.tpl mob_lead_knot.tpl mob_creeper_armor.tpl mob_zombie_villager.tpl mob_dragon_eyes.tpl mob_dragon_exploding.tpl mob_crystal_beam.tpl mob_wither_invulnerable.tpl
define pet_texture
$(1).tpl: $(2) | $$(BUILD)
	python3 -c "from PIL import Image; import sys; Image.open(sys.argv[1]).convert('RGBA').save(sys.argv[2])" "$$<" "$$(BUILD)/$(1).png"
	gxtexconv -i "$$(BUILD)/$(1).png" -o "$$@" colfmt=5

endef
$(foreach n,tame angry collar,$(eval $(call pet_texture,mob_wolf_$(n),textures/entity/wolf/wolf_$(n).png)))
$(foreach n,black red siamese,$(eval $(call pet_texture,mob_cat_$(n),textures/entity/cat/$(n).png)))
$(foreach n,iron gold diamond,$(eval $(call pet_texture,mob_barding_$(n),textures/entity/horse/armor/horse_armor_$(n).png)))
$(foreach n,donkey mule,$(eval $(call pet_texture,mob_$(n),textures/entity/horse/$(n).png)))
$(foreach n,zombie skeleton,$(eval $(call pet_texture,mob_undead_$(n),textures/entity/horse/horse_$(n).png)))
$(eval $(call pet_texture,mob_lead_knot,textures/entity/lead_knot.png))
$(eval $(call pet_texture,mob_creeper_armor,textures/entity/creeper/creeper_armor.png))
$(eval $(call pet_texture,mob_zombie_villager,textures/entity/zombie/zombie_villager.png))
$(eval $(call pet_texture,mob_wither_invulnerable,textures/entity/wither/wither_invulnerable.png))
$(eval $(call pet_texture,mob_dragon_eyes,textures/entity/enderdragon/dragon_eyes.png))
$(eval $(call pet_texture,mob_dragon_exploding,textures/entity/enderdragon/dragon_exploding.png))
$(eval $(call pet_texture,mob_crystal_beam,textures/entity/endercrystal/endercrystal_beam.png))

mob_enderman.tpl: textures/entity/enderman/enderman.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_enderman_eyes.tpl: textures/entity/enderman/enderman_eyes.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_squid.tpl: textures/entity/squid.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_bat.tpl: textures/entity/bat.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_zombie_pigman.tpl: textures/entity/zombie_pigman.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_mooshroom.tpl: textures/entity/cow/mooshroom.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_slime.tpl: textures/entity/slime/slime.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_magmacube.tpl: textures/entity/slime/magmacube.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_ghast.tpl: textures/entity/ghast/ghast.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_ghast_shooting.tpl: textures/entity/ghast/ghast_shooting.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_blaze.tpl: textures/entity/blaze.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_snowman.tpl: $(BUILD)/snowman_rgba.png
	gxtexconv -i "$<" -o "$@" colfmt=5

# The snow golem's carved pumpkin as a 16 pixel cube sheet, from the block textures.
$(BUILD)/pumpkin_head.png: tools/prepare_pumpkin_head.py textures/blocks/pumpkin_top.png textures/blocks/pumpkin_side.png textures/blocks/pumpkin_face_off.png | $(BUILD)
	python3 "$<" "$@"

mob_pumpkin_head.tpl: $(BUILD)/pumpkin_head.png
	gxtexconv -i "$<" -o "$@" colfmt=5

# The same with the lit face, a Halloween zombie's jack o'lantern.
$(BUILD)/jack_head.png: tools/prepare_pumpkin_head.py textures/blocks/pumpkin_top.png textures/blocks/pumpkin_side.png textures/blocks/pumpkin_face_on.png | $(BUILD)
	python3 "$<" "$@" on

book.tpl: textures/gui/book.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_jack_head.tpl: $(BUILD)/jack_head.png
	gxtexconv -i "$<" -o "$@" colfmt=5

$(BUILD)/snowman_rgba.png: textures/entity/snowman.png | $(BUILD)
	python3 -c "from PIL import Image; import sys; Image.open(sys.argv[1]).convert('RGBA').save(sys.argv[2])" "$<" "$@"

mob_villager.tpl: textures/entity/villager/villager.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_farmer.tpl: textures/entity/villager/farmer.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_librarian.tpl: textures/entity/villager/librarian.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_priest.tpl: textures/entity/villager/priest.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_smith.tpl: textures/entity/villager/smith.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_butcher.tpl: textures/entity/villager/butcher.png
	gxtexconv -i "$<" -o "$@" colfmt=5

$(BUILD)/horse_rgba_%.png: textures/entity/horse/horse_%.png | $(BUILD)
	python3 -c "from PIL import Image; import sys; Image.open(sys.argv[1]).convert('RGBA').save(sys.argv[2])" "$<" "$@"

mob_horse_%.tpl: $(BUILD)/horse_rgba_%.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_witch.tpl: textures/entity/witch.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_wither.tpl: textures/entity/wither/wither.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_wither_skeleton.tpl: textures/entity/skeleton/wither_skeleton.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_ender_crystal.tpl: $(BUILD)/endercrystal_rgba.png
	gxtexconv -i "$<" -o "$@" colfmt=5

mob_ender_dragon.tpl: $(BUILD)/dragon_rgba.png
	gxtexconv -i "$<" -o "$@" colfmt=5

# The dragon sheet is palettised and the crystal sheet is twice the size its model samples, so both go through a plain RGBA copy.
$(BUILD)/dragon_rgba.png: textures/entity/enderdragon/dragon.png | $(BUILD)
	python3 -I -c "from PIL import Image; import sys; Image.open(sys.argv[1]).convert('RGBA').save(sys.argv[2])" "$<" "$@"

$(BUILD)/endercrystal_rgba.png: textures/entity/endercrystal/endercrystal.png | $(BUILD)
	python3 -I -c "from PIL import Image; import sys; Image.open(sys.argv[1]).convert('RGBA').save(sys.argv[2])" "$<" "$@"

mob_iron_golem.tpl: textures/entity/iron_golem.png
	gxtexconv -i "$<" -o "$@" colfmt=5

# Textures are read from the SD card at startup, so they are staged in build/sd rather than linked into the DOL.
HORSE_TPLS := $(foreach n,white creamy chestnut brown black gray darkbrown markings_white markings_whitefield markings_whitedots markings_blackdots,mob_horse_$(n).tpl)
TEXTURE_ASSETS := end_sky.tpl end_portal.tpl block_tiles.tpl tint_tiles.tpl water_strip.tpl lava_strip.tpl sky_sprites.tpl cloud_tile.tpl font.tpl destroy_stages.tpl hud_icons.tpl hud_widgets.tpl items.tpl creative_ui.tpl container_ui.tpl skin.tpl mob_pig.tpl mob_pig_saddle.tpl mob_cow.tpl mob_sheep.tpl mob_sheep_fur.tpl mob_chicken.tpl mob_zombie.tpl mob_skeleton.tpl mob_creeper.tpl mob_spider.tpl mob_cave_spider.tpl mob_spider_eyes.tpl mob_silverfish.tpl mob_wolf.tpl mob_ocelot.tpl mob_enderman.tpl mob_enderman_eyes.tpl mob_squid.tpl mob_bat.tpl mob_zombie_pigman.tpl mob_mooshroom.tpl mob_slime.tpl mob_magmacube.tpl mob_ghast.tpl mob_ghast_shooting.tpl mob_blaze.tpl mob_snowman.tpl mob_pumpkin_head.tpl mob_jack_head.tpl mob_villager.tpl mob_farmer.tpl mob_librarian.tpl mob_priest.tpl mob_smith.tpl mob_butcher.tpl mob_iron_golem.tpl mob_witch.tpl mob_wither.tpl mob_wither_skeleton.tpl mob_ender_crystal.tpl mob_ender_dragon.tpl $(HORSE_TPLS) $(PET_TPLS) arrow.tpl boat.tpl minecart.tpl painting.tpl armor.tpl sign.tpl rain.tpl snow.tpl xp_orb.tpl particles.tpl fire_strip.tpl portal_strip.tpl explosion.tpl shadow.tpl underwater.tpl pumpkinblur.tpl beacon_beam.tpl enchant_book.tpl beacon_ui.tpl glint.tpl book.tpl achievement.tpl menu_logo.tpl menu_widgets.tpl menu_panorama.tpl menu_options.tpl menu_controls_wii.tpl menu_controls_gc.tpl
SD_TEXTURES := $(addprefix $(BUILD)/sd/wii-blocks/textures/,$(TEXTURE_ASSETS))

$(BUILD)/sd/wii-blocks/textures/%.tpl: %.tpl | $(BUILD)
	@mkdir -p $(dir $@)
	cp "$<" "$@"

assets: $(SD_TEXTURES)

$(TARGET).elf: $(OBJECTS) $(THIRD_PARTY_OBJECTS)
	$(CC) $^ $(LDFLAGS) $(LIBPATHS) $(LIBS) -o "$@"

clean:
	@rm -rf $(BUILD) $(TARGET).elf $(TARGET).dol $(TARGET).elf.map mob_squid.tpl mob_bat.tpl mob_zombie_pigman.tpl mob_mooshroom.tpl mob_slime.tpl mob_magmacube.tpl mob_ghast.tpl mob_ghast_shooting.tpl mob_blaze.tpl mob_snowman.tpl mob_pumpkin_head.tpl mob_villager.tpl mob_farmer.tpl mob_librarian.tpl mob_priest.tpl mob_smith.tpl mob_butcher.tpl mob_iron_golem.tpl mob_witch.tpl mob_wither.tpl mob_wither_skeleton.tpl mob_ender_crystal.tpl mob_ender_dragon.tpl $(HORSE_TPLS) $(PET_TPLS) mob_pig.tpl mob_pig_saddle.tpl mob_cow.tpl mob_sheep.tpl mob_sheep_fur.tpl mob_chicken.tpl mob_zombie.tpl mob_skeleton.tpl arrow.tpl boat.tpl minecart.tpl painting.tpl armor.tpl sign.tpl rain.tpl snow.tpl xp_orb.tpl particles.tpl fire_strip.tpl portal_strip.tpl explosion.tpl shadow.tpl underwater.tpl pumpkinblur.tpl beacon_beam.tpl enchant_book.tpl beacon_ui.tpl glint.tpl mob_creeper.tpl mob_spider.tpl items.tpl items.tpl.o items_tpl.h block_tiles.tpl block_tiles.tpl.o block_tiles_tpl.h tint_tiles.tpl tint_tiles.tpl.o tint_tiles_tpl.h water_strip.tpl water_strip.tpl.o water_strip_tpl.h lava_strip.tpl lava_strip.tpl.o lava_strip_tpl.h sky_sprites.tpl sky_sprites.tpl.o sky_sprites_tpl.h cloud_tile.tpl cloud_tile.tpl.o cloud_tile_tpl.h font.tpl font.tpl.o font_tpl.h font_widths.h destroy_stages.tpl destroy_stages.tpl.o destroy_stages_tpl.h menu_logo.tpl menu_logo.tpl.o menu_logo_tpl.h menu_widgets.tpl menu_widgets.tpl.o menu_widgets_tpl.h menu_panorama.tpl menu_panorama.tpl.o menu_panorama_tpl.h menu_options.tpl menu_options.tpl.o menu_options_tpl.h menu_controls_wii.tpl menu_controls_wii.tpl.o menu_controls_wii_tpl.h menu_controls_gc.tpl menu_controls_gc.tpl.o menu_controls_gc_tpl.h hud_icons.tpl hud_icons.tpl.o hud_icons_tpl.h hud_widgets.tpl hud_widgets.tpl.o hud_widgets_tpl.h creative_ui.tpl creative_ui.tpl.o creative_ui_tpl.h container_ui.tpl container_ui.tpl.o container_ui_tpl.h skin.tpl skin.tpl.o skin_tpl.h

run:
	wiiload $(TARGET).dol

-include $(OBJECTS:.o=.d)