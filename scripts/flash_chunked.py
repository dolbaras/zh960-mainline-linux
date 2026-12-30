#!/usr/bin/python3
"""Запись файла в блочное устройство MT6582 через adb с проверкой (adb теряет байты!).
Кусок 8 МиБ: push в tmpfs /dev, сверка MD5, dd на нужное смещение; в конце — сброс кэша и
чтение назад с MD5 каждого куска. usage:
  flash_chunked.py FILE DEVICE OFFSET_BYTES [--yes]
  пример (recovery): flash_chunked.py img /dev/block/mmcblk0 0x2d80000 --yes
OFFSET кратен 512. По умолчанию — только проверка без записи (dry-run)."""
import os as _os
_os.environ["ANDROID_SERIAL"] = _os.environ.get("ADB_SERIAL", "0123456789ABCDEF")
import subprocess, sys, os, hashlib, tempfile
f, dev, off = sys.argv[1], sys.argv[2], int(sys.argv[3], 0)
go = "--yes" in sys.argv
CH = 8 * 1048576
data = open(f, "rb").read()
data += b"\0" * (-len(data) % 512)   # кратно сектору
assert off % 512 == 0
size = len(data); n = -(-size // CH)
print(f"{f}: {size} bytes -> {dev} @ {off:#x}, {n} chunks, {'WRITE' if go else 'DRY-RUN'}")
sh = lambda c: subprocess.run(["adb", "shell", c], capture_output=True, text=True).stdout.replace("\r", "")
md5_dev_range = lambda o, l: sh(f"toybox dd if={dev} bs=512 skip={o//512} count={-(-l//512)} 2>/dev/null | md5sum").split()[:1]
tmp = tempfile.NamedTemporaryFile(delete=False); tmp.close()
for i in range(n):
    c = data[i*CH:(i+1)*CH]; hm = hashlib.md5(c).hexdigest()
    pad = (-len(c)) % 512
    if not go: continue
    for att in range(1, 8):
        open(tmp.name, "wb").write(c)
        subprocess.run(["adb", "push", tmp.name, "/dev/zh_chunk.bin"], capture_output=True)
        if sh("md5sum /dev/zh_chunk.bin").split()[:1] == [hm]:
            break
        print(f"chunk {i}: push retry {att}", flush=True)
    else: sys.exit("push failed")
    r = sh(f"toybox dd if=/dev/zh_chunk.bin of={dev} bs=512 seek={(off+i*CH)//512} conv=notrunc 2>&1; sync")
    if "dd:" in r or "records out" not in r:
        sys.exit(f"dd write failed on chunk {i}: {r.strip()}")
    print(f"chunk {i+1}/{n} written", flush=True)
if go:
    sh("echo 3 > /proc/sys/vm/drop_caches")
    bad = 0
    for i in range(n):
        c = data[i*CH:(i+1)*CH]
        r = sh(f"toybox dd if={dev} bs=512 skip={(off+i*CH)//512} count={len(c)//512} 2>/dev/null | md5sum").split()[:1]
        ok = r == [hashlib.md5(c).hexdigest()]
        bad += not ok
        print(f"verify chunk {i+1}/{n}: {'OK' if ok else 'MISMATCH'}", flush=True)
    sh("rm -f /dev/zh_chunk.bin")
    print("RESULT:", "OK" if not bad else f"{bad} BAD CHUNKS")
os.unlink(tmp.name)
