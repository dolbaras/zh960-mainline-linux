#!/usr/bin/python3
"""Читает из Android журнал ядра Linux, который тестовый init сохранил в expdb (Android-адрес 0x18480000).
usage: read_linux_log.py [grep-regex]  -> research/last_linux_dmesg_clean.txt"""
import os as _os
_os.environ["ANDROID_SERIAL"] = _os.environ.get("ADB_SERIAL", "0123456789ABCDEF")
import subprocess, re, sys, os
P = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
raw = subprocess.run(["adb", "shell", "toybox dd if=/dev/block/mmcblk0 bs=512 skip=$((0x18480000/512)) count=700 2>/dev/null"], capture_output=True).stdout
if raw[:8] != b"ZH960LG1": sys.exit("в expdb нет журнала (magic=%r)" % raw[:8])
n = int.from_bytes(raw[8:12], "little"); seq = int.from_bytes(raw[12:16], "little")
t = raw[16:16 + n].decode("utf-8", "replace")
out = []
for l in t.splitlines():
    m = re.match(r"(\d+),(\d+),(\d+),[^;]*;(.*)", l)
    if m: out.append("[%8.3f] %s" % (int(m[3]) / 1e6, m[4].replace("\\x09", "\t")))
    elif l.startswith(" ") or not l.strip(): continue
    else: out.append(l)
open(P + "/research/last_linux_dmesg_clean.txt", "w").write("\n".join(out))
print("seq", seq, "строк", len(out))
if len(sys.argv) > 1: print("\n".join(l for l in out if re.search(sys.argv[1], l)))
