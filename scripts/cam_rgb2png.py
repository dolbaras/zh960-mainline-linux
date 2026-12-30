#!/usr/bin/env python3
"""RGB24 (V4L2_PIX_FMT_RGB24) или YUYV -> PNG:  cam_rgb2png.py in.raw out.png ширина высота [rgb|yuyv]"""
import struct
import sys
import zlib


def png(path, w, h, rgb):
    raw = b"".join(b"\0" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def main():
    src, dst, w, h = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
    fmt = sys.argv[5] if len(sys.argv) > 5 else "rgb"
    d = open(src, "rb").read()
    if fmt == "rgb":
        png(dst, w, h, d[:w * h * 3])
        return
    out = bytearray()
    cl = lambda v: 0 if v < 0 else 255 if v > 255 else int(v)
    for i in range(0, w * h * 2, 4):
        y0, u, y1, v = d[i:i + 4]
        for y in (y0, y1):
            c = 1.164 * (y - 16)
            out += bytes((cl(c + 1.596 * (v - 128)), cl(c - 0.392 * (u - 128) - 0.813 * (v - 128)), cl(c + 2.017 * (u - 128))))
    png(dst, w, h, bytes(out))


main()
