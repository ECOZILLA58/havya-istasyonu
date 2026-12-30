# Havya istasyonu

CrowPanel Advance 2.8" (ESP32-S3) ile 2 havya (JBC T245/C245) ve sıcak hava kolu kontrolü.

- `havya_istasyonu/` yazılım (Arduino)
- `main` dalına gönderilen her yeni sürüm GitHub'da kendiliğinden derlenir ve `yayin` dalına konur.
- Kart yeni sürümü **AYARLAR > GUNCELLE** sayfasından indirir.

Yeni sürüm çıkarmak için `havya_istasyonu/config.h` içindeki `SURUM` bir artırılır, `DEGISIKLIK.txt`'nin ilk satırına ne değiştiği yazılır.

İlk kurulum USB ile yapılır: ESP32S3 Dev Module, USB CDC On Boot: Enabled, Flash 16MB, PSRAM: OPI, Partition: 16M Flash (3MB APP/9.9MB FATFS).
