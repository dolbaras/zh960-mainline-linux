#!/bin/sh
# Минимальная замена pycryptodomex (на планшете нет компилятора, готового armv7-musl колеса тоже нет) для xiaomi-ble:
# AES-CCM только расшифровка (как использует xiaomi_ble.parser: update(aad) + decrypt(), без проверки тега) и ARC4.
# Нужна лишь для штатной прошивки Xiaomi (MiBeacon); прошивка pvvx/BTHome идёт через bthome-ble и её не требует.
set -e
D=$(/opt/ha/bin/python3 -c "import site;print(site.getsitepackages()[0])")/Cryptodome
mkdir -p "$D/Cipher"
: > "$D/__init__.py"; : > "$D/Cipher/__init__.py"
cat > "$D/Cipher/AES.py" <<'PY'
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
MODE_CCM = 8
class _Ccm:
    def __init__(self, key, nonce, mac_len):
        self.key, self.nonce = key, nonce
    def update(self, aad):
        pass
    def decrypt(self, data):
        n = 15 - len(self.nonce)
        ctr = bytes([n - 1]) + self.nonce + (1).to_bytes(n, "big")
        d = Cipher(algorithms.AES(self.key), modes.CTR(ctr)).decryptor()
        return d.update(data) + d.finalize()
def new(key, mode, nonce=None, mac_len=16, **kw):
    if mode != MODE_CCM:
        raise NotImplementedError("shim: только CCM")
    return _Ccm(key, nonce, mac_len)
PY
cat > "$D/Cipher/ARC4.py" <<'PY'
class _Rc4:
    def __init__(self, key):
        s = list(range(256)); j = 0
        for i in range(256):
            j = (j + s[i] + key[i % len(key)]) & 255; s[i], s[j] = s[j], s[i]
        self.s, self.i, self.j = s, 0, 0
    def _run(self, data):
        s, i, j, out = self.s, self.i, self.j, bytearray()
        for b in data:
            i = (i + 1) & 255; j = (j + s[i]) & 255; s[i], s[j] = s[j], s[i]
            out.append(b ^ s[(s[i] + s[j]) & 255])
        self.i, self.j = i, j
        return bytes(out)
    encrypt = decrypt = _run
def new(key):
    return _Rc4(key)
PY
echo "shim -> $D"
