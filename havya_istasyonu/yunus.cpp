#include <Arduino.h>
#include <SPI.h>
#include <FS.h>
#include <SD.h>
#include "config.h"
#include "yunus.h"

static uint8_t  *video = nullptr;
static uint32_t *kareBas = nullptr, *kareBoy = nullptr;
static int       kareSay = 0;

static void birak()
{
  free(video);   video = nullptr;
  free(kareBas); kareBas = nullptr;
  free(kareBoy); kareBoy = nullptr;
  kareSay = 0;
}

static const char *dosyaOku()
{
  File f = SD.open(YUNUS_DOSYA, FILE_READ);
  if (!f) return "KARTTA VIDEO YOK";
  size_t boy = f.size();
  if (boy < 1000 || boy > YUNUS_EN_BUYUK) { f.close(); return "VIDEO BOYUTU UYGUN DEGIL"; }
  video   = (uint8_t *)ps_malloc(boy);
  kareBas = (uint32_t *)ps_malloc(sizeof(uint32_t) * YUNUS_EN_COK_KARE);
  kareBoy = (uint32_t *)ps_malloc(sizeof(uint32_t) * YUNUS_EN_COK_KARE);
  if (!video || !kareBas || !kareBoy) { f.close(); return "BELLEK YETMEDI"; }

  size_t n = 0;
  while (n < boy) {
    size_t r = f.read(video + n, min((size_t)32768, boy - n));
    if (r == 0 || r > boy - n) break;
    n += r;
  }
  f.close();
  if (n != boy) return "VIDEO OKUNAMADI";

  // Her kare FFD8 ile baslar, FFD9 ile biter
  size_t i = 0;
  while (i + 1 < boy && kareSay < YUNUS_EN_COK_KARE) {
    if (video[i] != 0xFF || video[i + 1] != 0xD8) { i++; continue; }
    size_t bas = i;
    i += 2;
    while (i + 1 < boy && !(video[i] == 0xFF && video[i + 1] == 0xD9)) i++;
    if (i + 1 >= boy) break;                       // yarim kalan son kare
    i += 2;
    kareBas[kareSay] = bas;
    kareBoy[kareSay] = i - bas;
    kareSay++;
  }
  return kareSay ? "" : "VIDEO BOZUK";
}

const char *yunusYukle()
{
  if (kareSay > 0) return "";                      // daha once okundu
  static SPIClass spi(HSPI);                       // ekran ayri SPI hattinda
  spi.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI);
  const char *hata = "SD KART OKUNAMADI";
  if (SD.begin(PIN_SD_CS, spi, 40000000) || SD.begin(PIN_SD_CS, spi, 10000000)) {
    hata = dosyaOku();
    if (hata[0]) birak();
    SD.end();
  }
  spi.end();
  Serial.printf("Ekran koruyucu: %s, %d kare\n", hata[0] ? hata : "hazir", kareSay);
  return hata;
}

int yunusKareSayisi() { return kareSay; }

const uint8_t *yunusKare(int i, uint32_t &boy)
{
  if (i < 0 || i >= kareSay) { boy = 0; return nullptr; }
  boy = kareBoy[i];
  return video + kareBas[i];
}
