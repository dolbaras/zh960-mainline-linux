#!/usr/bin/python3
"""Распаковка boot.img v0 (MTK): usage unpack_bootimg.py IMG OUTDIR -> header.txt, kernel.mtk, ramdisk.mtk, kernel.bin, ramdisk.cpio.gz"""
import struct, sys, os
img, out = sys.argv[1:3]
os.makedirs(out, exist_ok=True)
d = open(img, "rb").read()
f = struct.unpack("<8s10I16s512s32s1024s", d[:1632])
ksz, kaddr, rsz, raddr, ssz, saddr, taddr, page = f[1:9]
cmd = f[11].split(b"\0")[0].decode()
pad = lambda n: (n + page - 1) // page * page
k = d[page:page + ksz]; r = d[page + pad(ksz):page + pad(ksz) + rsz]
open(out + "/kernel.mtk", "wb").write(k); open(out + "/ramdisk.mtk", "wb").write(r)
open(out + "/kernel.bin", "wb").write(k[512:]); open(out + "/ramdisk.cpio.gz", "wb").write(r[512:])
open(out + "/header.txt", "w").write(f"kernel_addr={kaddr:#x} ramdisk_addr={raddr:#x} second_addr={saddr:#x} tags_addr={taddr:#x} page={page}\ncmdline={cmd}\nkernel_mtk_name={k[8:40].split(b'\\0')[0]} ramdisk_mtk_name={r[8:40].split(b'\\0')[0]}\n")
print(open(out + "/header.txt").read())
