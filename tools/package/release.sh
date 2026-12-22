#!/bin/sh
# The one distribution folder, rebuilt by every "make":
#   handoff/release/sd-card/  the unpacked card: copy its contents to the root of a real SD card
#   handoff/release/sd.raw    the same files as a card image for Dolphin
# The image is updated in place, so the worlds and options saved on it stay.
set -e
cd "$(dirname "$0")/../.."
REL=handoff/release
CARD=$REL/sd-card
mkdir -p "$CARD/apps/wii-blocks" "$CARD/wii-blocks/textures"
cp wii-blocks.dol "$CARD/apps/wii-blocks/boot.dol"
cp tools/package/meta.xml "$CARD/apps/wii-blocks/meta.xml"
cp build/sd/wii-blocks/textures/*.tpl "$CARD/wii-blocks/textures/"

# Sounds and music come from the local Minecraft assets, and are redone only when the list of them changes.
STAMP=$REL/.sounds-stamp
if [ ! -f "$STAMP" ] || [ tools/prepare_sounds.py -nt "$STAMP" ]; then
	if python3 tools/prepare_sounds.py --out "$CARD/wii-blocks"; then
		touch "$STAMP"
	else
		echo "release: sounds were not staged; the card has whatever it had before"
	fi
fi

if ! command -v mcopy >/dev/null; then
	echo "release: mtools is not installed, so sd.raw was not updated"
	exit 0
fi
if pgrep -x "dolphin-emu|dolphin-emu-nog" >/dev/null; then
	echo "release: Dolphin is running, so sd.raw was NOT updated (it could corrupt the card). Close it and run make again."
	exit 0
fi
export MTOOLS_SKIP_CHECK=1
if [ ! -f "$REL/sd.raw" ]; then
	mformat -C -T 524288 -h 16 -s 63 -H 0 -i "$REL/sd.raw" ::
fi
mcopy -s -o -D o -i "$REL/sd.raw" "$CARD/apps" "$CARD/wii-blocks" ::/
echo "release: $CARD and $REL/sd.raw are up to date"
