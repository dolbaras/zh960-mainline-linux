#!/bin/sh
# Тест наушников (запускать НА планшете, наушники вставлены): показывает состояние ACCDET и играет тон 1 кГц.
# Ожидание: при вставленных наушниках звук ТОЛЬКО в наушниках, динамик молчит; после вынимания — наоборот.
D=/sys/kernel/debug/mt6582-afe/accdet
python3 - <<'PY'
import wave, struct, math
w = wave.open('/tmp/tone1k.wav', 'wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(48000)
w.writeframes(b''.join(struct.pack('<hh', int(12000 * math.sin(2 * math.pi * 1000 * i / 48000)), int(12000 * math.sin(2 * math.pi * 1000 * i / 48000))) for i in range(48000 * 3)))
w.close()
PY
st() { echo "ACCDET: $(head -1 $D)"; }
st
for v in 30 50 70; do
	amixer -q -c0 sset Master ${v}% 2>/dev/null
	echo ">>> громкость ${v}%: тон 1 кГц, 3 с — в НАУШНИКАХ слышно? в динамике тихо?"
	aplay -q -D plughw:0,0 /tmp/tone1k.wav
	sleep 1
done
echo
echo "Теперь ВЫНЬТЕ наушники (у вас 15 с)…"; sleep 15
st
echo ">>> наушники вынуты: тон должен звучать из ДИНАМИКА"
aplay -q -D plughw:0,0 /tmp/tone1k.wav
amixer -q -c0 sset Master 100% 2>/dev/null
echo "Готово. Сообщите: (1) в наушниках слышно, динамик молчал? (2) искажения на 70%? (3) после вынимания динамик заиграл?"
