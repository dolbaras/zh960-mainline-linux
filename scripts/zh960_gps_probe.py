#!/usr/bin/env python3
"""Проба канала /dev/stpgps: повторяет начало рукопожатия стокового mnld и печатает всё, что присылает чип. Запускать на планшете.

Формат пакета (проверен на 41 пакете перехвата research/android-live/gpslog_chip_android.txt):
    aa f0 | длина(2, LE) = тело + 2 | тип fe | данные | сумма(2, LE) = сумма байт от длины до конца данных | aa 0f
Прежняя версия добивала пакет нулями без суммы и хвоста — такой пакет DSP не обязан замечать.
"""
import os
import select
import sys
import time


def pkt(body):
    head = (len(body) + 2).to_bytes(2, 'little') + body
    return b'\xaa\xf0' + head + (sum(head) & 0xffff).to_bytes(2, 'little') + b'\xaa\x0f'


# первый пакет mnld (116 байт): в перехвате видны первые 32 байта, остальное считаем нулями
sync = bytes.fromhex('08fe1a0000000000c301a5020000000000580080 0480 7b0021000000'.replace(' ', ''))
SYNC = pkt(sync + bytes(108 - len(sync)))
ASK = pkt(bytes.fromhex('05fe0400'))
assert len(SYNC) == 116 and ASK == bytes.fromhex('aaf0060005fe04000d01aa0f')


def drain(fd, sec):
    end, got = time.time() + sec, b''
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], max(0, end - time.time()))
        if r:
            d = os.read(fd, 4096)
            got += d
            print('  R %d: %s' % (len(d), d[:40].hex(' ')), flush=True)
    return got


if __name__ == '__main__':
    fd = os.open('/dev/stpgps', os.O_RDWR)
    print('открыт', flush=True)
    got = drain(fd, 1.0)
    for i in range(int(sys.argv[1]) if len(sys.argv) > 1 else 5):
        print('W sync', os.write(fd, SYNC), flush=True)
        got += drain(fd, 0.4)
        for _ in range(3):
            print('W ask', os.write(fd, ASK), flush=True)
            got += drain(fd, 0.3)
    print('всего принято байт:', len(got))
    os.close(fd)
