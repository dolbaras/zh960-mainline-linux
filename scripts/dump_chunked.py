#!/usr/bin/python3
"""Надёжный дамп блочного устройства через adb: куски по 64 МиБ, MD5 каждого считается на
устройстве и сверяется с принятым на хосте; при несовпадении кусок перечитывается.
(adb exec-out теряет байты на длинных потоках — подтверждено двумя дампами.)
usage: dump_chunked.py DEVICE SIZE_BYTES OUTFILE   — возобновляемый (OUTFILE.state)"""
import os as _os
_os.environ["ANDROID_SERIAL"] = _os.environ.get("ADB_SERIAL", "0123456789ABCDEF")
import subprocess, sys, os, hashlib, time, json
dev, size, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
BS, CH = 1048576, 64                       # блок 1 МиБ, кусок 64 блока
nblk = -(-size // BS); nch = -(-nblk // CH)
state_f = out + ".state"
done = set(json.load(open(state_f))) if os.path.exists(state_f) else set()
fd = os.open(out, os.O_RDWR | os.O_CREAT)
os.ftruncate(fd, size)
t0 = time.time()
for i in range(nch):
    if i in done: continue
    skip = i * CH
    want = min(CH * BS, size - skip * BS)
    cmd = f"toybox dd if={dev} bs={BS} skip={skip} count={CH} 2>/dev/null"
    for attempt in range(1, 8):
        r = subprocess.run(["adb", "shell", cmd + " | md5sum"], capture_output=True, text=True)
        dmd5 = r.stdout.split()[0] if r.stdout.split() else ""
        data = subprocess.run(["adb", "exec-out", cmd], capture_output=True).stdout
        hmd5 = hashlib.md5(data).hexdigest()
        if dmd5 == hmd5 and len(data) == want:
            os.pwrite(fd, data, skip * BS); break
        print(f"chunk {i}: retry {attempt} (dev {dmd5[:8]} host {hmd5[:8]} len {len(data)}/{want})", flush=True)
    else:
        sys.exit(f"chunk {i}: failed after retries")
    done.add(i); json.dump(sorted(done), open(state_f, "w"))
    if i % 8 == 0:
        el = time.time() - t0
        print(f"[{time.strftime('%T')}] {len(done)}/{nch} chunks, {el/60:.1f} min", flush=True)
os.fsync(fd); os.close(fd)
print("DONE", flush=True)
