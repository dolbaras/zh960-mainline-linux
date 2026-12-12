#!/usr/bin/python3
"""Android boot image v0 packer (mkbootimg из Ubuntu сломан: нет модуля gki).
usage: pack_bootimg.py KERNEL RAMDISK OUT [kernel_addr ramdisk_addr second_addr tags_addr]"""
import struct, sys, hashlib
kf, rf, out = sys.argv[1:4]
ka, ra, sa, ta = (int(x, 0) for x in (sys.argv[4:8] or ("0x10008000", "0x11000000", "0x10f00000", "0x10000100")))
PAGE = 2048
k, r = open(kf, "rb").read(), open(rf, "rb").read()
h = hashlib.sha1()
for blob in (k, r, b""):
    h.update(blob); h.update(struct.pack("<I", len(blob)))
hdr = struct.pack("<8s10I16s512s32s1024s", b"ANDROID!", len(k), ka, len(r), ra, 0, sa, ta, PAGE, 0, 0,
                  b"", b"", h.digest(), b"")
pad = lambda b: b + b"\0" * (-len(b) % PAGE)
open(out, "wb").write(pad(hdr) + pad(k) + pad(r))
print(f"{out}: kernel {len(k)}, ramdisk {len(r)}")
