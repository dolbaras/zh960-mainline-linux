#!/usr/bin/env python3
"""RAW Bayer (дамп IMGO из zh960-cam-bringup) -> PNG без внешних библиотек.

  cam_raw2png.py frame.raw out.png W H [формат] [паттерн] [строка_байт]

формат:  pack10  (4 пикселя в 5 байтах, как MIPI RAW10: 4 старших байта + байт младших битов)
         pack10b (10 бит, биты подряд little-endian)
         u16     (16 бит на пиксель, значение 10/12 бит младшими)
         raw8
паттерн: rggb | bggr | grbg | gbrg (порядок первых двух пикселей первой строки и второй строки), по умолчанию bggr
Вывод — «половинное» разрешение (каждый квадрат 2x2 -> один пиксель), баланс белого по средним, гамма 2.2.
Если строка_байт не задана, берётся минимальная для формата (в драйвере строка выравнивается на 16 байт).
"""
import struct
import sys
import zlib


def png(path, w, h, rgb):
    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                           chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def unpack_line(buf, off, w, fmt):
    if fmt == "raw8":
        return [b << 2 for b in buf[off:off + w]]
    if fmt == "u16":
        return list(struct.unpack_from("<%dH" % w, buf, off))
    if fmt == "pack10":
        out = []
        for i in range(0, w, 4):
            b = buf[off + i // 4 * 5: off + i // 4 * 5 + 5]
            if len(b) < 5:
                out += [0] * 4
                continue
            low = b[4]
            out += [(b[0] << 2) | (low & 3), (b[1] << 2) | ((low >> 2) & 3), (b[2] << 2) | ((low >> 4) & 3),
                    (b[3] << 2) | ((low >> 6) & 3)]
        return out[:w]
    if fmt == "pack10b":
        n = (w * 10 + 7) // 8
        v = int.from_bytes(buf[off:off + n], "little")
        return [(v >> (10 * i)) & 1023 for i in range(w)]
    raise SystemExit("неизвестный формат " + fmt)


def main():
    a = sys.argv
    if len(a) < 5:
        print(__doc__)
        sys.exit(1)
    src, dst, w, h = a[1], a[2], int(a[3]), int(a[4])
    fmt = a[5] if len(a) > 5 else "pack10"
    pat = a[6] if len(a) > 6 else "bggr"
    buf = open(src, "rb").read()
    minb = {"raw8": w, "u16": w * 2, "pack10": (w + 3) // 4 * 5, "pack10b": (w * 10 + 7) // 8}[fmt]
    stride = int(a[7]) if len(a) > 7 else minb
    hw, hh = w // 2, h // 2
    # индексы каналов в квадрате 2x2: (R, G1, G2, B) по паттерну
    pos = {"rggb": (0, 1, 2, 3), "bggr": (3, 1, 2, 0), "grbg": (1, 0, 3, 2), "gbrg": (2, 0, 3, 1)}[pat]
    planes = []
    for y in range(hh):
        l0 = unpack_line(buf, 2 * y * stride, w, fmt)
        l1 = unpack_line(buf, (2 * y + 1) * stride, w, fmt)
        row = []
        for x in range(hw):
            q = (l0[2 * x], l0[2 * x + 1], l1[2 * x], l1[2 * x + 1])
            row.append((q[pos[0]], (q[pos[1]] + q[pos[2]]) // 2, q[pos[3]]))
        planes.append(row)
    mean = [1.0, 1.0, 1.0]
    n = hw * hh
    for c in range(3):
        mean[c] = sum(p[c] for r in planes for p in r) / n or 1.0
    top = max(mean)
    gain = [top / m for m in mean]
    mx = max(max(p) for r in planes for p in r) or 1
    out = bytearray()
    for r in planes:
        for p in r:
            for c in range(3):
                v = min(1.0, p[c] * gain[c] / mx)
                out.append(int(255 * v ** (1 / 2.2)))
    png(dst, hw, hh, bytes(out))
    print("записано %s: %dx%d, средние R/G/B = %.1f/%.1f/%.1f, максимум %d" % (dst, hw, hh, mean[0], mean[1], mean[2], mx))


main()
