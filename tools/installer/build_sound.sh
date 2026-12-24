#!/bin/sh
# Builds convert.wasm, the sound converter of the installer page. Needs clang with wasm-ld, and the unpacked sources of libogg 1.3.6 and libvorbis 1.3.7 from
# https://downloads.xiph.org/releases/. Usage: build_sound.sh <libogg folder> <libvorbis folder>
set -e
O=$(cd "$1" && pwd)
V=$(cd "$2" && pwd)
cd "$(dirname "$0")"
set --
for f in analysis bitrate block codebook envelope floor0 floor1 info lookup lpc lsp mapping0 mdct psy registry res0 sharedbook smallft synthesis vorbisenc window; do
	set -- "$@" "$V/lib/$f.c"
done
FLAGS="--target=wasm32 -O3 -ffast-math -w -Ilibc"
clang $FLAGS -fno-builtin -c libc/libc.c -o libc.o
clang $FLAGS -nostdlib "-I$O/include" "-I$V/include" "-I$V/lib" -DSTB_VORBIS_NO_STDIO -DSTB_VORBIS_NO_PUSHDATA_API \
	-Wl,--no-entry -Wl,-z,stack-size=4194304 -Wl,--strip-all -o convert.wasm convert.c libc.o ../../third_party/stb_vorbis.c "$O/src/bitwise.c" "$O/src/framing.c" "$@"
rm libc.o
ls -l convert.wasm
