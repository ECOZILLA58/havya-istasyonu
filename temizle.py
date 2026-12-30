#!/usr/bin/env python3
"""PC'de derlenen ESP32 yaziliminin icindeki kullanici klasoru yolunu siler, saglama toplamlarini yeniler.
kullanim: temizle.py <girdi.bin> <cikti.bin>"""
import hashlib, re, struct, sys
b = bytearray(open(sys.argv[1], 'rb').read())
assert b[0] == 0xE9 and b[23] == 1, 'ESP32 yazilimi degil'
n = 0
for m in re.finditer(rb'[A-Za-z]:\\Users\\[^\\\0]+', bytes(b)):
    b[m.start():m.end()] = b'x' * (m.end() - m.start())   # ayni uzunluk: adresler kaymaz
    n += 1
p, x = 24, 0xEF
for _ in range(b[1]):
    boy = struct.unpack_from('<I', b, p + 4)[0]
    for v in b[p + 8:p + 8 + boy]: x ^= v
    p += 8 + boy
p += 15 - p % 16                                          # toplam, 16'nin katinin son baytinda
b[p] = x
b[p + 1:p + 33] = hashlib.sha256(b[:p + 1]).digest()
assert p + 33 == len(b), 'dosya sonu beklenenden farkli'
open(sys.argv[2], 'wb').write(b)
print(n, 'yol silindi')
