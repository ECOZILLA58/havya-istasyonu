#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include <Update.h>
#include <esp_http_client.h>
#include <esp_crt_bundle.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>
#include "config.h"
#include "guncelle.h"

#define AG_EN_COK        16
#define KAYIT_EN_COK      4      // hatirlanan ag sayisi
#define BAGLANMA_MS   15000

enum GunIs : uint8_t { IS_YOK, IS_TARA, IS_DENE, IS_KONTROL, IS_INDIR };

static portMUX_TYPE gKilit = portMUX_INITIALIZER_UNLOCKED;
static GunBilgi bilgi = {};
static GunAg    aglar[AG_EN_COK];
static int      agSayisi = 0;
static volatile GunIs is = IS_YOK;
static volatile bool wifiAcik = false;
static char deneAd[33], deneSifre[65];
static volatile int sonNeden = 0;                  // son kopma nedeni (yanlis sifre ayrimi icin)

// surum.txt icerigi
static struct { int surum; uint32_t boyut; char sha[65]; char dosya[40]; } yeni;

static void durumYaz(GunDurum d, const char *mesaj = "")
{
  portENTER_CRITICAL(&gKilit);
  bilgi.durum = d;
  strlcpy(bilgi.mesaj, mesaj, sizeof bilgi.mesaj);
  portEXIT_CRITICAL(&gKilit);
}

// ---------------------------------------------------------------------
//  Kayitli aglar (NVS "wifi": a0/s0 .. a3/s3, en son basarili olan basta)
// ---------------------------------------------------------------------
static bool kayitOku(int i, char *ad, char *sifre)
{
  Preferences p;
  char k[4];
  ad[0] = sifre[0] = 0;
  if (!p.begin("wifi", true)) return false;
  snprintf(k, sizeof k, "a%d", i); if (p.isKey(k)) p.getString(k, ad, 33);
  snprintf(k, sizeof k, "s%d", i); if (p.isKey(k)) p.getString(k, sifre, 65);
  p.end();
  return ad[0] != 0;
}

static void kayitlariYaz(char ad[][33], char sifre[][65], int n)
{
  Preferences p;
  char k[4];
  if (!p.begin("wifi", false)) return;
  for (int i = 0; i < KAYIT_EN_COK; i++) {
    snprintf(k, sizeof k, "a%d", i); if (i < n) p.putString(k, ad[i]);    else if (p.isKey(k)) p.remove(k);
    snprintf(k, sizeof k, "s%d", i); if (i < n) p.putString(k, sifre[i]); else if (p.isKey(k)) p.remove(k);
  }
  p.end();
}

// sifre NULL: agi unut
static void kayitGuncelle(const char *ad, const char *sifre)
{
  static char a[KAYIT_EN_COK + 1][33], s[KAYIT_EN_COK + 1][65];
  int n = 0;
  if (sifre) { strlcpy(a[0], ad, 33); strlcpy(s[0], sifre, 65); n = 1; }
  for (int i = 0; i < KAYIT_EN_COK; i++)
    if (kayitOku(i, a[n], s[n]) && strcmp(a[n], ad) != 0 && n < KAYIT_EN_COK) n++;
  kayitlariYaz(a, s, min(n, KAYIT_EN_COK));
}

static bool kayitBul(const char *ad, char *sifre)
{
  char a[33];
  for (int i = 0; i < KAYIT_EN_COK; i++) if (kayitOku(i, a, sifre) && !strcmp(a, ad)) return true;
  return false;
}

// ---------------------------------------------------------------------
//  Wi-Fi
// ---------------------------------------------------------------------
static void wifiAc()
{
  if (wifiAcik) return;
  static bool olay = false;
  if (!olay) {
    olay = true;
    WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t b) { sonNeden = b.wifi_sta_disconnected.reason; },
                 ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  }
  WiFi.persistent(false);                          // sifreyi sadece biz, baglanti basariliysa kaydederiz
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  wifiAcik = true;
}

static void tara()
{
  static GunAg y[AG_EN_COK];
  int n = 0;
  char bos[65];
  wifiAc();
  const int bulunan = WiFi.scanNetworks();
  for (int i = 0; i < bulunan; i++) {              // sonuclar gucluden zayifa siralidir
    String ad = WiFi.SSID(i);
    if (!ad.length() || ad.length() > 32) continue;
    bool var = false;
    for (int j = 0; j < n; j++) if (ad == y[j].ad) var = true;
    if (var || n >= AG_EN_COK) continue;
    strlcpy(y[n].ad, ad.c_str(), 33);
    y[n].guc = WiFi.RSSI(i);
    y[n].sifreli = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
    y[n].kayitli = kayitBul(y[n].ad, bos);
    n++;
  }
  WiFi.scanDelete();
  portENTER_CRITICAL(&gKilit);
  memcpy(aglar, y, sizeof aglar);
  agSayisi = n;
  portEXIT_CRITICAL(&gKilit);
}

static bool baglan(const char *ad, const char *sifre)
{
  wifiAc();
  if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == ad) return true;
  portENTER_CRITICAL(&gKilit); strlcpy(bilgi.ag, ad, sizeof bilgi.ag); portEXIT_CRITICAL(&gKilit);
  durumYaz(GUN_BAGLANIYOR);
  for (int deneme = 0; deneme < 2; deneme++) {     // ilk deneme bazen bosa gider
    WiFi.disconnect();
    vTaskDelay(pdMS_TO_TICKS(200));
    sonNeden = 0;
    WiFi.begin(ad, sifre[0] ? sifre : NULL);
    const uint32_t t0 = millis();
    while (millis() - t0 < BAGLANMA_MS) {
      if (WiFi.status() == WL_CONNECTED) return true;
      if (sonNeden && millis() - t0 > 1500) break;
      vTaskDelay(pdMS_TO_TICKS(100));
    }
  }
  return false;
}

static bool sifreYanlis()
{
  return sonNeden == WIFI_REASON_AUTH_FAIL || sonNeden == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
         sonNeden == WIFI_REASON_HANDSHAKE_TIMEOUT;
}

static void baglantiHatasi()
{
  portENTER_CRITICAL(&gKilit); bilgi.ag[0] = 0; portEXIT_CRITICAL(&gKilit);
  durumYaz(GUN_HATA, sifreYanlis() ? "Wi-Fi sifresi yanlis" : "Wi-Fi'ye baglanilamadi");
}

// ---------------------------------------------------------------------
//  HTTPS (sunucu sertifikasi dogrulanir)
// ---------------------------------------------------------------------
static esp_http_client_handle_t httpAc(const char *dosya, int &boy, char *hata, size_t hataBoy)
{
  char url[160];
  snprintf(url, sizeof url, "https://raw.githubusercontent.com/%s/yayin/%s", GUN_DEPO, dosya);
  esp_http_client_config_t c = {};
  c.url = url;
  c.crt_bundle_attach = esp_crt_bundle_attach;
  c.timeout_ms = 15000;
  c.buffer_size = 4096;
  c.user_agent = "havya-istasyonu";
  esp_http_client_handle_t h = esp_http_client_init(&c);
  if (!h) { strlcpy(hata, "Bellek yetmedi", hataBoy); return NULL; }
  if (esp_http_client_open(h, 0) != ESP_OK) {
    strlcpy(hata, "Internete cikilamadi", hataBoy);
    esp_http_client_cleanup(h);
    return NULL;
  }
  boy = esp_http_client_fetch_headers(h);
  const int kod = esp_http_client_get_status_code(h);
  if (kod != 200) {
    snprintf(hata, hataBoy, kod == 404 ? "Dosya bulunamadi" : "Sunucu hatasi %d", kod);
    boy = -kod;
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return NULL;
  }
  return h;
}

static void httpKapat(esp_http_client_handle_t h) { esp_http_client_close(h); esp_http_client_cleanup(h); }

static void surumSor()
{
  char hata[64], metin[512];
  int boy = 0, n = 0;
  durumYaz(GUN_SORUYOR);
  if (!GUN_DEPO[0]) { durumYaz(GUN_HATA, "Guncelleme adresi girilmemis"); return; }
  esp_http_client_handle_t h = httpAc("surum.txt", boy, hata, sizeof hata);
  if (!h) { if (boy == -404) durumYaz(GUN_GUNCEL); else durumYaz(GUN_HATA, hata); return; }   // 404: hic yayin yok
  while (n < (int)sizeof metin - 1) {
    const int r = esp_http_client_read(h, metin + n, sizeof metin - 1 - n);
    if (r <= 0) break;
    n += r;
  }
  metin[n] = 0;
  httpKapat(h);

  char aciklama[64] = "";
  yeni.surum = 0; yeni.boyut = 0; yeni.sha[0] = yeni.dosya[0] = 0;
  char *yer = NULL;
  for (char *s = strtok_r(metin, "\r\n", &yer); s; s = strtok_r(NULL, "\r\n", &yer)) {
    if      (!strncmp(s, "surum=", 6))    yeni.surum = atoi(s + 6);
    else if (!strncmp(s, "boyut=", 6))    yeni.boyut = strtoul(s + 6, NULL, 10);
    else if (!strncmp(s, "sha256=", 7))   strlcpy(yeni.sha, s + 7, sizeof yeni.sha);
    else if (!strncmp(s, "dosya=", 6))    strlcpy(yeni.dosya, s + 6, sizeof yeni.dosya);
    else if (!strncmp(s, "aciklama=", 9)) strlcpy(aciklama, s + 9, sizeof aciklama);
  }
  if (!yeni.surum || yeni.boyut < 100000 || strlen(yeni.sha) != 64 || !yeni.dosya[0]) {
    durumYaz(GUN_HATA, "Surum bilgisi okunamadi");
    return;
  }
  portENTER_CRITICAL(&gKilit);
  bilgi.yeniSurum = yeni.surum;
  strlcpy(bilgi.aciklama, aciklama, sizeof bilgi.aciklama);
  portEXIT_CRITICAL(&gKilit);
  durumYaz(yeni.surum > SURUM ? GUN_YENI_VAR : GUN_GUNCEL);
}

static void indir()
{
  char hata[64] = "";
  int boy = 0;
  portENTER_CRITICAL(&gKilit); bilgi.yuzde = 0; portEXIT_CRITICAL(&gKilit);
  durumYaz(GUN_INDIRIYOR);
  esp_http_client_handle_t h = httpAc(yeni.dosya, boy, hata, sizeof hata);
  if (!h) { durumYaz(GUN_HATA, hata); return; }
  uint8_t *tampon = (uint8_t *)malloc(4096);
  if (!tampon || !Update.begin(yeni.boyut, U_FLASH)) {
    durumYaz(GUN_HATA, tampon ? "Kartta ikinci yazilim yeri yok" : "Bellek yetmedi");
    free(tampon);
    httpKapat(h);
    return;
  }
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts(&sha, 0);
  uint32_t alinan = 0;
  while (alinan < yeni.boyut) {
    const int r = esp_http_client_read(h, (char *)tampon, 4096);
    if (r <= 0) { strlcpy(hata, "Indirme yarida kesildi", sizeof hata); break; }
    if (alinan + r > yeni.boyut) { strlcpy(hata, "Dosya boyu tutmuyor", sizeof hata); break; }
    if (Update.write(tampon, r) != (size_t)r) { strlcpy(hata, "Hafizaya yazilamadi", sizeof hata); break; }
    mbedtls_sha256_update(&sha, tampon, r);
    alinan += r;
    portENTER_CRITICAL(&gKilit); bilgi.yuzde = alinan * 100ULL / yeni.boyut; portEXIT_CRITICAL(&gKilit);
    vTaskDelay(1);                                 // ekrana ve kontrol gorevine sira birak
  }
  uint8_t oz[32];
  mbedtls_sha256_finish(&sha, oz);
  mbedtls_sha256_free(&sha);
  free(tampon);
  httpKapat(h);
  if (!hata[0]) {
    char yazi[65];
    for (int i = 0; i < 32; i++) snprintf(yazi + 2 * i, 3, "%02x", oz[i]);
    if (strcasecmp(yazi, yeni.sha) != 0) strlcpy(hata, "Dosya bozuk indi, tekrar dene", sizeof hata);
  }
  if (hata[0]) { Update.abort(); durumYaz(GUN_HATA, hata); return; }   // calisan yazilim yerinde duruyor

  Preferences p;                                   // acilamazsa geri donuldugunu soyleyebilmek icin
  if (p.begin("wifi", false)) { p.putInt("dene", yeni.surum); p.end(); }
  if (!Update.end(true)) { durumYaz(GUN_HATA, "Yazilim onaylanmadi"); return; }
  durumYaz(GUN_BITTI);
  vTaskDelay(pdMS_TO_TICKS(2500));                 // ekranda gorunsun
  WiFi.disconnect(true);
  ESP.restart();
}

// ---------------------------------------------------------------------
//  Arka plan gorevi
// ---------------------------------------------------------------------
static void gorevGun(void *)
{
  char ad[33], sifre[65];
  switch (is) {
    case IS_TARA:
      durumYaz(GUN_TARIYOR);
      tara();
      durumYaz(GUN_BOS);
      break;
    case IS_DENE:
      if (!baglan(deneAd, deneSifre)) {
        if (sifreYanlis()) kayitGuncelle(deneAd, NULL);              // kayitli sifre degismisse yeniden sorulsun
        baglantiHatasi();
        break;
      }
      kayitGuncelle(deneAd, deneSifre);
      surumSor();
      break;
    case IS_KONTROL: {
      if (WiFi.status() == WL_CONNECTED) { surumSor(); break; }
      durumYaz(GUN_TARIYOR);
      tara();
      bool gorundu = false, tamam = false;
      for (int i = 0; i < agSayisi && !tamam; i++) {
        if (!aglar[i].kayitli) continue;
        gorundu = true;
        strlcpy(ad, aglar[i].ad, sizeof ad);
        if (!kayitBul(ad, sifre)) continue;
        tamam = baglan(ad, sifre);
        if (!tamam && sifreYanlis()) { kayitGuncelle(ad, NULL); break; }   // sifre degismis: yeniden sorulsun
      }
      if (tamam) surumSor();
      else if (gorundu) baglantiHatasi();
      else durumYaz(GUN_AG_SEC);
      break;
    }
    case IS_INDIR:
      indir();
      break;
    default: break;
  }
  memset(deneSifre, 0, sizeof deneSifre);
  memset(sifre, 0, sizeof sifre);
  is = IS_YOK;
  vTaskDelete(NULL);
}

static void isBaslat(GunIs i)
{
  if (is != IS_YOK) return;
  is = i;
  if (xTaskCreatePinnedToCore(gorevGun, "guncelle", 12288, NULL, 1, NULL, 1) != pdPASS) {
    is = IS_YOK;
    durumYaz(GUN_HATA, "Bellek yetmedi");
  }
}

// ---------------------------------------------------------------------
//  Arayuzun cagirdiklari
// ---------------------------------------------------------------------
GunBilgi gunBilgi()
{
  portENTER_CRITICAL(&gKilit); GunBilgi b = bilgi; portEXIT_CRITICAL(&gKilit);
  b.bagli = wifiAcik && WiFi.status() == WL_CONNECTED;
  b.guc = b.bagli ? WiFi.RSSI() : 0;
  return b;
}

bool gunKayitliAgVar()
{
  char ad[33], sifre[65];
  bool var = false;
  for (int i = 0; i < KAYIT_EN_COK && !var; i++) var = kayitOku(i, ad, sifre);
  memset(sifre, 0, sizeof sifre);
  return var;
}

bool gunMesgul()   { return is != IS_YOK; }
int  gunAgSayisi() { return agSayisi; }

GunAg gunAgOku(int i)
{
  GunAg a = {};
  portENTER_CRITICAL(&gKilit); if (i >= 0 && i < agSayisi) a = aglar[i]; portEXIT_CRITICAL(&gKilit);
  return a;
}

void gunTara()    { isBaslat(IS_TARA); }
void gunKontrol() { isBaslat(IS_KONTROL); }
void gunIndir()   { if (gunBilgi().durum == GUN_YENI_VAR) isBaslat(IS_INDIR); }

void gunAgDene(const char *ad, const char *sifre)
{
  if (is != IS_YOK) return;
  strlcpy(deneAd, ad, sizeof deneAd);
  strlcpy(deneSifre, sifre, sizeof deneSifre);
  isBaslat(IS_DENE);
}

void gunAgSec(const char *ad)
{
  char sifre[65];
  if (kayitBul(ad, sifre)) gunAgDene(ad, sifre);
  memset(sifre, 0, sizeof sifre);
}

void gunKapat()
{
  if (is != IS_YOK) return;
  if (wifiAcik) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    wifiAcik = false;
  }
  portENTER_CRITICAL(&gKilit); bilgi = {}; agSayisi = 0; portEXIT_CRITICAL(&gKilit);
}

// Arduino acilista yeni yazilimi hemen "saglam" saymasin; gunAcilisTamam() karar versin.
// O cagrilmadan kart cokerse acilis yukleyicisi eski yazilima doner.
extern "C" bool verifyRollbackLater() { return true; }

void gunAcilisTamam()
{
  esp_ota_img_states_t d;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &d) == ESP_OK && d == ESP_OTA_IMG_PENDING_VERIFY)
    esp_ota_mark_app_valid_cancel_rollback();
}

int gunGeriDonulen()
{
  Preferences p;
  int d = 0;
  if (p.begin("wifi", true)) { d = p.getInt("dene", 0); p.end(); }
  return d > SURUM ? d : 0;
}
