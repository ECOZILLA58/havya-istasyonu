#pragma once
#include <stdint.h>

// Ekran koruyucu videosu: SD karttaki ham MJPEG dosyasi bir kez PSRAM'e okunur, kart sonra birakilir.
const char *yunusYukle();                          // "" = hazir, degilse ekranda gosterilecek hata
int yunusKareSayisi();
const uint8_t *yunusKare(int i, uint32_t &boy);    // i. karenin JPEG verisi
