#!/usr/bin/python3
"""usage: run_baremetal.py NAME [EXTRA_CFLAGS...]
Собирает tools/baremetal/NAME.c, шьёт в recovery, перезагружает, ждёт Android и печатает
CORE_0 PC/FP/SP из /proc/aed/reboot-reason (канал вывода без экрана)."""
import os as _os
_os.environ["ANDROID_SERIAL"] = _os.environ.get("ADB_SERIAL", "0123456789ABCDEF")
import subprocess, sys, os, time, re
P = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
name = sys.argv[1]; extra = " ".join(sys.argv[2:])
def sh(cmd, **kw): return subprocess.run(cmd, shell=True, capture_output=True, text=True, **kw)
def wait_android(timeout=300):
    t0 = time.time()
    while time.time() - t0 < timeout:
        r = sh("adb shell getprop sys.boot_completed", timeout=20) if True else None
        if r.stdout.strip() == "1": return True
        time.sleep(3)
    return False
env = dict(os.environ, EXTRA_CFLAGS=extra)
b = subprocess.run([f"{P}/scripts/build_baremetal.sh", name], env=env, capture_output=True, text=True)
if b.returncode: print(b.stdout[-800:], b.stderr[-1500:]); sys.exit("build failed")
if not wait_android(60): sys.exit("device not in Android")
f = subprocess.run(["python3", "-I", f"{P}/scripts/flash_chunked.py", os.path.expanduser(f"~/build/zh960/out/{name}.img"),
                    "/dev/block/mmcblk0", "0x2d80000", "--yes"], capture_output=True, text=True)
if "RESULT: OK" not in f.stdout: print(f.stdout[-500:]); sys.exit("flash failed")
sh("adb reboot recovery"); time.sleep(25)
if not wait_android(400): sys.exit("Android did not come back")
r = sh("adb shell cat /proc/aed/reboot-reason").stdout
for l in r.splitlines():
    if l.startswith("WDT") or l.startswith("CORE_0"): print(l)
m = re.search(r"CORE_0 PC = (0x[0-9a-f]+).*FP = (0x[0-9a-f]+), SP = (0x[0-9a-f]+)", r)
if m: print("PC,FP,SP =", m.groups())
