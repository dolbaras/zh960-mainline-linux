#!/usr/bin/env python3
# Клиент HAL-протокола mnld (1 байт: 0=init, 2=stop, 3=start) — запускать на планшете, mnld уже работает в chroot.
import socket, os, sys, time, select
D = '/root/andr/data/gps_mnl/'
# /dev/gps в chroot: движок открывает его как tty (termios) и пишет туда NMEA — подставляем pty
M, S = os.openpty()
L = '/root/andr/dev/gps'
try: os.unlink(L)
except FileNotFoundError: pass
os.symlink(os.ttyname(S), L)
rx = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
try: os.unlink(D + 'mnld2hal')
except FileNotFoundError: pass
rx.bind(D + 'mnld2hal'); os.chmod(D + 'mnld2hal', 0o666)
rx.settimeout(1)
tx = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
def cmd(b): tx.sendto(bytes([b]), D + 'hal2mnld')
dur = int(sys.argv[1]) if len(sys.argv) > 1 else 40
cmd(0); time.sleep(1); cmd(3)
end = time.time() + dur
while time.time() < end:
    r, _, _ = select.select([rx, M], [], [], 1)
    for f in r:
        if f is M:
            print('NMEA/pty:', os.read(M, 4096).decode('latin1').strip(), flush=True)
        else:
            print('sock:', repr(rx.recv(4096)[:200]), flush=True)
cmd(2)
