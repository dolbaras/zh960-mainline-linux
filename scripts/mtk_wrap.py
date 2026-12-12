#!/usr/bin/python3
"""Add the 512-byte MediaTek header (magic 0x58881688, size, name, 0xFF fill) used by LK."""
import struct, sys
src, dst, name = sys.argv[1:4]
data = open(src, "rb").read()
hdr = struct.pack("<II32s", 0x58881688, len(data), name.encode()) .ljust(512, b"\xff")
open(dst, "wb").write(hdr + data)
print(f"{dst}: {len(data)} + 512 header ({name})")
