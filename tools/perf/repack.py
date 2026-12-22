#!/usr/bin/env python3
"""Rewrites a Wii ELF as one page-aligned segment, which qemu user mode can map. Usage: repack.py in.elf out.elf"""
import struct, sys
data = open(sys.argv[1], "rb").read()
entry, phoff = struct.unpack(">II", data[24:32])
phentsize, phnum = struct.unpack(">HH", data[42:46])
segs = []
for i in range(phnum):
    t, off, va, pa, fsz, msz, fl, al = struct.unpack(">8I", data[phoff + i * phentsize:][:32])
    if t == 1 and msz and va >= 0x80000000:
        segs.append((va, data[off:off + fsz], msz))
lo = min(s[0] for s in segs) & ~0xFFF
hi = max(s[0] + s[2] for s in segs)
file_end = max(s[0] + len(s[1]) for s in segs)
image = bytearray(file_end - lo)
for va, content, _ in segs:
    image[va - lo:va - lo + len(content)] = content
head = data[:16] + struct.pack(">HHIIIIIHHHHHH", 2, 20, 1, entry, 52, 0, 0, 52, 32, 1, 0, 0, 0)
head += struct.pack(">8I", 1, 0x1000, lo, lo, len(image), hi - lo, 7, 0x1000)
open(sys.argv[2], "wb").write(head.ljust(0x1000, b"\0") + image)
