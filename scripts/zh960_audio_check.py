#!/usr/bin/env python3
# Анализ записи (WAV S16): RMS, пик и амплитуды на заданных частотах (Гёрцель). Запуск НА планшете после петли динамик->микрофон:
#   (arecord -D hw:0 -f S16_LE -r 48000 -c 2 -d 4 r.wav &) ; aplay -D hw:0 tone1k.wav ; python3 zh960_audio_check.py r.wav 1000 3000
import wave, math, struct, sys
def an(path, freqs):
    w = wave.open(path); n = w.getnframes(); sr = w.getframerate(); ch = w.getnchannels()
    d = struct.unpack("<%dh" % (n * ch), w.readframes(n))[::ch]
    d = d[sr // 2:]
    n = len(d); rms = math.sqrt(sum(x * x for x in d) / n); pk = max(abs(x) for x in d)
    def g(f):
        k = 2 * math.pi * f / sr; c = 2 * math.cos(k); s1 = s2 = 0.0
        for x in d:
            s0 = x + c * s1 - s2; s2 = s1; s1 = s0
        return math.sqrt(max(s1 * s1 + s2 * s2 - c * s1 * s2, 0)) * 2 / n
    out = {f: round(g(f), 1) for f in freqs}
    print("%s sr=%d ch=%d rms=%.1f peak=%d" % (path, sr, ch, rms, pk), out)
an(sys.argv[1], [int(x) for x in sys.argv[2:]])
