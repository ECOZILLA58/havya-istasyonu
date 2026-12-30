#!/bin/bash
# Derlenen yazilimi "yayin" dalina koyar: havya_<surum>.bin + surum.txt
# kullanim: yayinla.sh <bin> <depo adresi>
set -euo pipefail
bin=$1; depo=$2
surum=$(sed -nE 's/^#define SURUM +([0-9]+).*/\1/p' havya_istasyonu/config.h)
aciklama=$(head -1 DEGISIKLIK.txt | cut -c1-60)
[ -n "$surum" ] || { echo "SURUM bulunamadi"; exit 1; }
boyut=$(stat -c %s "$bin")
[ "$boyut" -le 3145728 ] || { echo "Yazilim 3 MB'den buyuk"; exit 1; }
[ "$(head -c1 "$bin" | od -An -tx1 | tr -d ' ')" = e9 ] || { echo "ESP32 yazilimi degil"; exit 1; }
d=$(mktemp -d)
if git ls-remote --exit-code --heads "$depo" yayin >/dev/null 2>&1; then
  git clone -q --depth 1 -b yayin "$depo" "$d"
  eski=$(sed -n 's/^surum=//p' "$d/surum.txt" 2>/dev/null || true)
  if [ "${eski:-0}" -ge "$surum" ]; then echo "Surum $surum zaten yayinda (son: $eski), yayinlanmadi"; exit 0; fi
else
  git init -q -b yayin "$d"; git -C "$d" remote add origin "$depo"
fi
cp "$bin" "$d/havya_$surum.bin"
printf 'surum=%s\nboyut=%s\nsha256=%s\ndosya=%s\naciklama=%s\n' \
  "$surum" "$boyut" "$(sha256sum "$bin" | cut -d' ' -f1)" "havya_$surum.bin" "$aciklama" > "$d/surum.txt"
ls "$d"/havya_*.bin | sort -V | head -n -3 | xargs -r rm      # son uc surum kalir
cd "$d"
git add -A
git -c user.name=yayin -c user.email=yayin@users.noreply.github.com commit -q -m "Surum $surum"
git push -q origin yayin
echo "Yayinlandi:"; cat surum.txt
