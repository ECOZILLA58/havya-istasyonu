// =====================================================================
//  Rework istasyonu - ANA PROGRAM (arayuz)
//  CrowPanel Advance 2.8" V1.2 (ESP32-S3)
//
//  Kontrol (olcum, PID, guvenlik) kontrol.cpp'de, core 0'da ayri gorevde.
//  Bu dosya sadece ekran ve dokunmatik (core 1).
//
//  Ana ekran:
//    - Uc kart: HAVYA 1, HAVYA 2, SICAK HAVA. Karta dokun = o kanalin ayar ekrani acilir.
//    - Her kartin altinda acma/kapama simgesi (uc takili degilse basilamaz)
//    - Ust: EMME (OTO > ACIK > KAPALI) ve AYAR (hatalari sifirla, dokunmatik ayari, kaydet)
//  Kanal ekrani:
//    - Buyuk [-] ve [+] ile sicaklik; sicak havada ikinci satirda fan hizi
//    - BASLAT/DURDUR; sol ustteki ok ana ekrana doner
//
//  Kalibrasyon (AYAR > KALIBRASYON): kanal sec > 200/300/400 noktasina dokun > cihaz isinir >
//    "SIMDI OLC" yazinca olc, okunan degeri gir, KAYDET. Sicak havada OTO PID de var.
//
//  Ekran koruyucu: KORUYUCU_DK dakika hicbir sey yapilmazsa SD karttaki yunus videosu oynar.
//    Video KARANLIK_DK dakika oynadiktan sonra ekran isigi tamamen soner. Ay dugmesi ekrani hemen karartir.
//    Ekrana dokununca ya da havya / sicak hava standdan kaldirilinca ana ekran geri gelir.
//    Ustteki "HAVYA ISTASYONU" yazisina 1 sn basili tutunca hemen baslar.
//
//  Guncelleme (AYAR > GUNCELLE): Wi-Fi'yi acar, yeni surum varsa indirir. Havyalar ve sicak hava kapaliyken calisir.
//
//  Arduino IDE: ESP32S3 Dev Module, USB CDC On Boot: Enabled, Flash 16MB,
//  PSRAM: OPI PSRAM, Partition: 16M Flash (3MB APP/9.9MB FATFS) - internetten guncelleme iki yazilim yeri ister.
//  Klasorde: config.h, kontrol.h, kontrol.cpp, guncelle.h, guncelle.cpp, yunus.h, yunus.cpp, LovyanGFX_Driver.h, pins_config.h
//
//  Acarken sira: once 24V, sonra USB (24V kapaliyken I2C hatti kilitlenir).
// =====================================================================

#include <Preferences.h>
#include "pins_config.h"
#include "LovyanGFX_Driver.h"
#include "config.h"
#include "kontrol.h"
#include "yunus.h"
#include "guncelle.h"
#include "arayuz_tipler.h"   // Arduino on-bildirimleri icin tipler ayri dosyada

// ---------- Ekran yonu ve dokunmatik (donanim testinde bulunan ayarlar) ----------
#define EKRAN_TERS       1
#define DOKUNMA_X_TERS   1
#define DOKUNMA_Y_TERS   1
#define BACKLIGHT_PIN   38

#define HEDEF_ADIM       5      // +/- her basista
#define TUS_TEKRAR_BAS 500      // basili tutunca bu kadar sonra hizli artar
#define TUS_TEKRAR_ARA 120
#define TUS_HIZLI_BAS 2000      // bu kadar basili tutunca adim iki katina cikar
#define EKRAN_YENILE_MS 200

LGFX gfx;
Preferences ekranAyar;

// ---------- Renkler (tasarimdaki palet) ----------
static constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
static const uint16_t C_ARKA   = rgb(0x0A, 0x10, 0x20);
static const uint16_t C_KART   = rgb(0x1B, 0x24, 0x38);
static const uint16_t C_CIZGI  = rgb(0x2A, 0x36, 0x52);
static const uint16_t C_YAZI   = rgb(0xF2, 0xF6, 0xFF);
static const uint16_t C_SOLUK  = rgb(0x9F, 0xB0, 0xCF);
static const uint16_t C_TURUNCU= rgb(0xFF, 0x8A, 0x3D);   // havya 1
static const uint16_t C_MAVI   = rgb(0x35, 0xD0, 0xFF);   // havya 2
static const uint16_t C_PEMBE  = rgb(0xFF, 0x5C, 0x8A);   // sicak hava
static const uint16_t C_YESIL  = rgb(0x3D, 0xDC, 0x97);
static const uint16_t C_KOYU_Y = rgb(0x12, 0x30, 0x2A);
static const uint16_t C_KIRMIZI= rgb(0xFF, 0x4D, 0x5E);
static const uint16_t C_SARI   = rgb(0xFF, 0xC8, 0x3D);
static const uint16_t C_KOYU   = rgb(0x1A, 0x0E, 0x05);
static const uint16_t C_PASIF  = rgb(0x4A, 0x57, 0x72);   // basilamayan dugme

static const uint16_t KANAL_RENK[3] = { C_TURUNCU, C_MAVI, C_PEMBE };
static const char    *KANAL_AD[3]   = { "HAVYA 1", "HAVYA 2", "SICAK HAVA" };

// ---------- Yerlesim (320 x 240) ----------
static bool icinde(const Kutu &k, int x, int y) { return x >= k.x && x < k.x + k.w && y >= k.y && y < k.y + k.h; }

static const Kutu K_BASLIK = {   6,   4, 308,  36 };
static const Kutu K_UYKU   = { 160,   4,  44,  36 };    // ay: ekrani hemen karartir
static const Kutu K_EMME   = { 208,   4,  58,  36 };
static const Kutu K_AYAR   = { 270,   4,  44,  36 };
static const Kutu K_KART[3]= { {6, 44, 98, 192}, {110, 44, 98, 192}, {214, 44, 100, 192} };
#define GUC_Y            185      // kartin bu satirdan asagisi acma/kapama, yukarisi ayar ekrani

// Kanal ekrani
static const Kutu K_GERI   = {   4,   4,  66,  44 };
static const Kutu K_D_BD   = {  80, 191, 160,  42 };
static const Kutu K_H_EKSI = {   6,  54,  96, 126 };    // havya: tek buyuk satir
static const Kutu K_H_ARTI = { 218,  54,  96, 126 };
static const Kutu K_S_EKSI = {   6,  54,  96,  60 };    // sicak hava: ust satir sicaklik
static const Kutu K_S_ARTI = { 218,  54,  96,  60 };
static const Kutu K_F_EKSI = {   6, 120,  96,  60 };    // sicak hava: alt satir fan
static const Kutu K_F_ARTI = { 218, 120,  96,  60 };

// Ayar sayfasi
static const Kutu K_A_RITIM   = { 10,  50, 176, 34 };
static const Kutu K_A_GUC     = { 192, 50, 118, 34 };
static const Kutu K_A_KALIB   = { 10,  88, 176, 34 };
static const Kutu K_A_GUNC    = { 192, 88, 118, 34 };
static const Kutu K_A_SIFIRLA = { 10, 126, 300, 34 };
static const Kutu K_A_DOKUNMA = { 10, 164, 300, 34 };
static const Kutu K_A_KAYDET  = { 10, 202, 300, 34 };

// Kalibrasyon sayfalari
static const Kutu K_KS[3]   = { {10, 56, 300, 54}, {10, 116, 300, 54}, {10, 176, 300, 54} };   // kanal secimi
static const Kutu K_KN[3]   = { {6, 56, 98, 96}, {111, 56, 98, 96}, {216, 56, 98, 96} };       // noktalar
static const Kutu K_KN_OTO  = {   6, 160, 150, 44 };
static const Kutu K_KN_FAB  = { 164, 160, 150, 44 };
static const Kutu K_GN_AG   = {  10,  54, 300, 36 };     // guncelle sayfasi
static const Kutu K_GN_BAS  = {  60, 191, 200, 42 };
static const Kutu K_WF_YENI = {  10, 204, 146, 32 };     // Wi-Fi listesi
static const Kutu K_WF_DIGER= { 164, 204, 146, 32 };
static const Kutu K_KO_KAY  = {  80, 191, 160, 42 };

// ---------- Durum ----------
static Sayfa sayfa = S_ANA;
static int secili = 0;              // kanal ekraninda acik olan: 0 havya 1, 1 havya 2, 2 sicak hava
static int hedef[3];
static int shFan = SH_FAN_VARSAYILAN;
static bool birakBekle = false;     // sayfa degisti: parmak kalkana kadar dokunma yok
static LGFX_Sprite sKart[3] = { LGFX_Sprite(&gfx), LGFX_Sprite(&gfx), LGFX_Sprite(&gfx) };
static LGFX_Sprite sBaslik(&gfx), sKanal(&gfx);
static char ayarMesaj[48] = "";
static uint32_t ayarMesajZaman = 0;
#define GUC_ONAY_MS 4000
static int gucSecim = GUC_VARSAYILAN;      // guc sayfasinda secili deger (kaydedilene kadar uygulanmaz)
static uint32_t gucOnay = 0;               // ilk KAYDET dokunusunun zamani (yuksek gucte ikinci onay beklenir)

// Kalibrasyon durumu
static int kalKanal = 0, kalNokta = 0;     // 0..2
static float kalDeger = 0;                 // kullanicinin girdigi olcum
static bool kalDegerGirildi = false;       // +/-'ye basildi mi (basilana kadar gostergeyi izler)
static uint32_t kalBas = 0, kalSabitBas = 0, kalDuzBas = 0;
static float kalDuzHam = 0;
static bool kalHazir = false;
static char kalMesaj[40] = "";
static bool kalMesajIyi = false;
static uint32_t kalMesajZaman = 0, kalFabZaman = 0;

// =====================================================================
//  Kanal bilgisi (kontrol cekirdeginden)
// =====================================================================

static KanalGor kanalOku(int k)
{
  KanalGor g;
  if (k < 2) {
    HavyaBilgi b = havyaBilgi(k + 1);
    g.acik = b.calisiyor;              // HATA'da da DURDUR gorunsun, basinca hata temizlenir
    g.sicaklik = b.sicaklik;
    g.sicaklikVar = (b.durum != HV_UC_YOK);
    g.ucYok = (b.durum == HV_UC_YOK);
    g.kisUykusu = (b.durum == HV_UYKU && b.standda && b.hedef == 0);
    g.ayi = b.durum == HV_ISINIYOR ? AYI_HALTER
          : b.durum == HV_HAZIR ? AYI_KAYNAKCI
          : b.durum == HV_UC_YOK ? AYI_OLU_TAKLIDI
          : b.durum == HV_KAPALI ? AYI_GAZETE
          : b.durum != HV_UYKU ? AYI_YOK
          : g.kisUykusu ? AYI_KIS_UYKUSU
          : (b.ritim != 0 || b.sicaklik > HAVYA_UYKU + 20) ? AYI_SOLUKLANAN : AYI_UYUKLAYAN;
    g.hedef = b.hedef;
    g.yuzde = b.yuzde;
    g.hata = b.hata;
    switch (b.durum) {
      case HV_KAPALI:   g.durumYazi = "KAPALI";   g.durumRenk = C_CIZGI;   break;
      case HV_ISINIYOR: g.durumYazi = "ISINIYOR"; g.durumRenk = KANAL_RENK[k]; break;
      case HV_HAZIR:    g.durumYazi = "HAZIR";    g.durumRenk = C_YESIL;   break;
      case HV_UYKU:                      // hala sicaksa ne icin bekledigi yazar, inince UYKU
        g.durumYazi = b.ritim == 2 ? "TEMPOLU" : b.ritim == 3 ? "KISA MOLA"
                    : (b.ritim == 1 || b.sicaklik > HAVYA_UYKU + 20) ? "SOGUYOR" : "UYKU";
        g.durumRenk = strcmp(g.durumYazi, "UYKU") ? C_SARI : C_CIZGI;
        if (g.kisUykusu) { g.durumYazi = "KIS UYKUSU"; g.durumRenk = C_MAVI; }
        break;
      case HV_UC_YOK:   g.durumYazi = "UC YOK";   g.durumRenk = C_SARI;    break;
      case HV_HATA:     g.durumYazi = "HATA";     g.durumRenk = C_KIRMIZI; break;
      default:          g.durumYazi = "TEST";     g.durumRenk = C_SARI;    break;
    }
  } else {
    ShBilgi b = shBilgi();
    g.acik = b.calisiyor;              // HATA'da da DURDUR gorunsun, basinca hata temizlenir
    g.sicaklik = b.sicaklik;
    g.sicaklikVar = (b.durum != SH_HATA) || b.sicaklik > 0;
    g.ucYok = false;
    g.kisUykusu = false;
    g.ayi = AYI_YOK;
    g.hedef = b.hedef;
    g.yuzde = b.yuzde;
    g.hata = b.hata;
    switch (b.durum) {
      case SH_KAPALI:       g.durumYazi = "KAPALI";   g.durumRenk = C_CIZGI;   break;
      case SH_FAN_BASLIYOR: g.durumYazi = "FAN";      g.durumRenk = C_MAVI;    break;
      case SH_ISINIYOR:     g.durumYazi = b.sinirda ? "KOL SINIRI" : "ISINIYOR"; g.durumRenk = b.sinirda ? C_SARI : C_PEMBE; break;
      case SH_HAZIR:        g.durumYazi = "HAZIR";    g.durumRenk = C_YESIL;   break;
      case SH_SOGUYOR:      g.durumYazi = "SOGUYOR";  g.durumRenk = C_MAVI;    break;
      case SH_STANDDA:      g.durumYazi = "STANDDA";  g.durumRenk = C_CIZGI;   break;
      case SH_HATA:         g.durumYazi = "HATA";     g.durumRenk = C_KIRMIZI; break;
      default:              g.durumYazi = "TEST";     g.durumRenk = C_SARI;    break;
    }
  }
  if (!g.hata) g.hata = "";
  return g;
}

// Durum hapi uzerindeki yazi rengi: acik zeminde koyu, koyu zeminde acik
static uint16_t hapYazi(uint16_t zemin) { return (zemin == C_CIZGI) ? rgb(0xC9, 0xD6, 0xF0) : C_KOYU; }

static bool kalStandda() { return kalKanal < 2 ? havyaBilgi(kalKanal + 1).standda : shBilgi().standda; }

// Ekranda gosterilecek hedef: az havada sicak hava sicakligi sinirlidir
static int gosterHedef(int k) { return k == 2 ? min(hedef[2], shHedefSiniri(shFan)) : hedef[k]; }

// =====================================================================
//  Cizim
// =====================================================================
static void derece(LGFX_Sprite &s, int x, int y, int r, uint16_t renk)
{
  s.drawCircle(x, y, r, renk);
  s.drawCircle(x, y, r - 1, renk);
}

// Ekran isleri (cizim, ekrana basma, dokunma okuma) sicaklik olcumunun disina denk getirilir.
// Her isin ne kadar surdugu olculur, bir dahaki sefere o kadar bos zaman beklenir.
enum { IS_BASLIK, IS_KART, IS_SAYFA, IS_BASMA, IS_DOKUNMA, IS_SAYISI };
#define IS_EN_UZUN 34                      // ms; iki olcum arasindaki bos zaman yaklasik bu kadar
static uint8_t isSure[IS_SAYISI] = { 10, 20, 30, 20, 3 };
static int isNo = -1;
static uint32_t isBas = 0;

static void isBitir()
{
  if (isNo < 0) return;
  gfx.waitDisplay();
  isSure[isNo] = min((uint32_t)IS_EN_UZUN, (uint32_t)(millis() - isBas + 2));
  isNo = -1;
  ekranIsiBitti();
}

static void isBasla(int no)
{
  isBitir();
  ekranIsiBasla(isSure[no]);
  isNo = no;
  isBas = millis();
}

static void sayfaBas(LGFX_Sprite &s)
{
  isBasla(IS_BASMA);
  s.pushSprite(0, 0);
  isBitir();
}

static bool calisanVar();
static void ekraniKarart();
static bool gunAcik = false;               // guncelleme sayfalarina girildi: cikinca Wi-Fi kapatilacak
static int  gunGeriDonulenSurum = 0;       // acilamadigi icin geri donulen surum (ekranda bir kez soylenir)

// Iki rengi karistirir (oran 0..255: b'nin payi)
static uint16_t karistir(uint16_t a, uint16_t b, int oran)
{
  int r = ((a >> 11) * (255 - oran) + (b >> 11) * oran) / 255;
  int y = (((a >> 5) & 63) * (255 - oran) + ((b >> 5) & 63) * oran) / 255;
  int m = ((a & 31) * (255 - oran) + (b & 31) * oran) / 255;
  return (r << 11) | (y << 5) | m;
}

// Uc takili degilken baslatilamaz (calisirken cikarilirsa kanal 1 sn icinde kapanir)
static bool baslatKilitli(const KanalGor &g) { return g.ucYok && !g.acik; }

// Acma/kapama simgesi: ustu acik halka + dikey cizgi
static void gucSimgesi(LGFX_Sprite &s, int x, int y, int r, uint16_t renk)
{
  s.fillArc(x, y, r, r - 2, -52, 232, renk);
  s.fillRect(x - 1, y - r - 1, 3, r + 1, renk);
}

static const uint16_t KURK = rgb(0x9A, 0x62, 0x38), KURK_KOYU = rgb(0x74, 0x46, 0x26),
                      BURUN = rgb(0xE3, 0xBC, 0x8E), SIYAH = rgb(0x22, 0x14, 0x0C);

// Kis uykusundaki ayi: nefes alir, "z"ler yukselir. x: sol kenar, y: zemin. Yaklasik 70 x 32 piksel.
static void uyuyanAyi(LGFX_Sprite &s, int x, int y, uint16_t zemin)
{
  const uint32_t t = millis();
  const float nefes = 0.5f + 0.5f * sinf(t * 6.2832f / 3200.0f);    // 0..1, 3.2 sn'de bir nefes
  const int n = (int)(nefes * 2.99f);                               // 0, 1, 2 piksel

  s.fillEllipse(x + 32, y - 1, 31, 2, karistir(zemin, TFT_BLACK, 90));        // golge
  s.fillCircle(x + 58, y - 9, 3, KURK_KOYU);                                  // kuyruk
  s.fillEllipse(x + 37, y - 10 - n / 2, 21, 10 + n / 2 + (n & 1), KURK);      // govde
  s.fillEllipse(x + 48, y - 5, 9, 5, KURK_KOYU);                              // arka bacak
  s.fillEllipse(x + 47, y - 6, 8, 4, KURK);
  s.fillEllipse(x + 53, y - 2, 5, 2, KURK_KOYU);                              // arka pati
  s.fillEllipse(x + 15, y - 2, 13, 2, KURK_KOYU);                             // on pati, bas ustunde
  s.fillCircle(x + 11, y - 19, 4, KURK_KOYU);                                 // kulaklar
  s.fillCircle(x + 24, y - 18, 4, KURK_KOYU);
  s.fillCircle(x + 11, y - 19, 2, BURUN);
  s.fillCircle(x + 24, y - 18, 2, BURUN);
  s.fillEllipse(x + 16, y - 11, 11, 9, KURK);                                 // bas
  s.fillEllipse(x + 10, y - 7, 6, 4, BURUN);                                  // agiz cevresi
  s.fillEllipse(x + 6, y - 9, 2, 1, SIYAH);                                   // burun
  s.drawFastHLine(x + 8, y - 5, 4, KURK_KOYU);                                // agiz
  s.drawPixel(x + 14, y - 13, SIYAH); s.drawFastHLine(x + 15, y - 12, 3, SIYAH); s.drawPixel(x + 18, y - 13, SIYAH);   // kapali goz

  for (int i = 0; i < 3; i++) {                                               // yukselen z'ler
    const float f = fmodf(t / 3200.0f + i / 3.0f, 1.0f);
    const int b = 4 + (int)(f * 3);                                           // yukseldikce buyur
    const int zx = x + 34 + (int)(f * 30), zy = y - 23 - (int)(f * 7);
    const float sonuk = f < 0.75f ? 1.0f : (1.0f - f) * 4;
    const uint16_t r = karistir(zemin, C_MAVI, (int)(255 * sonuk));
    s.drawFastHLine(zx, zy - b, b, r);
    s.drawLine(zx + b - 1, zy - b, zx, zy, r);
    s.drawFastHLine(zx, zy, b, r);
  }
}

// Onden bakan ayi basi. goz: 0 acik, 1 kapali, 2 sikili (zorlaniyor). agiz: 0 duz, 1 acik ve dili disarida, 2 disini sikan
static void ayiBasi(LGFX_Sprite &s, int cx, int cy, int goz, int agiz)
{
  for (int i = -1; i <= 1; i += 2) {
    s.fillCircle(cx + i * 7, cy - 6, 3, KURK_KOYU);
    s.fillCircle(cx + i * 7, cy - 6, 1, BURUN);
  }
  s.fillEllipse(cx, cy, 9, 8, KURK);
  s.fillEllipse(cx, cy + 3, 5, 4, BURUN);
  s.fillEllipse(cx, cy + 1, 2, 1, SIYAH);
  for (int i = -1; i <= 1; i += 2) {
    const int gx = cx + i * 5;
    if (goz == 0)      s.fillRect(i < 0 ? gx : gx - 1, cy - 3, 2, 3, SIYAH);
    else if (goz == 1) s.drawFastHLine(gx - 1, cy - 1, 3, SIYAH);
    else             { s.drawLine(gx + i, cy - 4, gx - i, cy - 2, SIYAH); s.drawLine(gx - i, cy - 2, gx + i, cy - 1, SIYAH); }
  }
  if (agiz == 0)      s.drawFastHLine(cx - 1, cy + 4, 3, KURK_KOYU);
  else if (agiz == 1) { s.fillRect(cx - 2, cy + 3, 5, 2, SIYAH); s.fillRect(cx - 1, cy + 5, 3, 3, C_PEMBE); }
  else                { s.fillRect(cx - 2, cy + 3, 5, 2, C_YAZI); s.drawPixel(cx, cy + 3, SIYAH); s.drawPixel(cx, cy + 4, SIYAH); }
}

static void terDamlasi(LGFX_Sprite &s, int x, int y)
{
  s.drawPixel(x, y, C_MAVI);
  s.fillRect(x - 1, y + 1, 3, 2, C_MAVI);
}

// Halter kaldiran ayi (isinirken). cx: orta, y: zemin
static void halterAyi(LGFX_Sprite &s, int cx, int y, uint16_t zemin)
{
  const float f = fmodf(millis() / 2400.0f, 1.0f);
  // 0..0.35 kaldirir, 0.7'ye kadar yukarida titreyerek tutar, sonra indirir
  float h = f < 0.35f ? f / 0.35f : f < 0.7f ? 1 : f < 0.9f ? 1 - (f - 0.7f) / 0.2f : 0;
  h = h * h * (3 - 2 * h);
  const bool tut = f >= 0.35f && f < 0.7f;
  const int cok = (int)((1 - h) * 2);                          // asagidayken hafif cokuk
  const int hy = y - 12 - (int)(h * 18) - ((tut && (millis() / 200) & 1) ? 1 : 0);   // halterin yuksekligi
  s.fillEllipse(cx, y - 1, 16, 2, karistir(zemin, TFT_BLACK, 90));
  for (int i = -1; i <= 1; i += 2) s.fillEllipse(cx + i * 6, y - 3, 4, 3, KURK_KOYU);  // ayaklar
  s.fillEllipse(cx, y - 8 + cok / 2, 9, 7, KURK);                                     // govde
  s.fillEllipse(cx, y - 7 + cok / 2, 5, 5, BURUN);                                    // gobek
  if (h > 0.5f) ayiBasi(s, cx, y - 18 + cok, 2, 2);
  for (int i = -1; i <= 1; i += 2) {                                                   // kollar
    const int ox = cx + i * 8, oy = y - 12 + cok, ex = cx + i * 13;
    for (int k = 0; k < 4; k++) s.drawLine(ox + i * (k / 2), oy + (k & 1), ex + i * (k / 2 - 1), hy + (k & 1), KURK_KOYU);
  }
  if (h <= 0.5f) ayiBasi(s, cx, y - 18 + cok, f > 0.9f ? 1 : 2, f > 0.9f ? 1 : 2);
  s.fillRect(cx - 24, hy - 1, 49, 2, C_SOLUK);                                         // halter
  for (int i = -1; i <= 1; i += 2) {
    s.fillRoundRect(cx + i * 21 - 1, hy - 5, 3, 10, 1, C_PASIF);
    s.fillRoundRect(cx + i * 18 - 1, hy - 4, 3, 8, 1, C_KIRMIZI);
    s.fillCircle(cx + i * 13, hy, 2, KURK);                                            // patiler
  }
  if (tut) { const int dy = (millis() / 200) % 3; terDamlasi(s, cx + 12, y - 24 + dy * 3); terDamlasi(s, cx - 12, y - 21 + dy * 3); }
}

// Oturan ayi. mod: AYI_SOLUKLANAN dili disarida soluklanir, AYI_UYUKLAYAN basi duser
static void oturanAyi(LGFX_Sprite &s, int cx, int y, uint16_t zemin, Ayi mod)
{
  const uint32_t t = millis();
  const float hiz = mod == AYI_SOLUKLANAN ? 900.0f : 3000.0f;
  const float nefes = 0.5f + 0.5f * sinf(t * 6.2832f / hiz);
  const int n = (int)(nefes * 1.99f);
  int by = 0, goz = 0, agiz = 0;
  if (mod == AYI_SOLUKLANAN) {
    by = 1 - n; agiz = 1; goz = (t % 2600) < 900 ? 1 : 0;
  } else {
    const float u = fmodf(t / 4000.0f, 1.0f);                   // basi yavas yavas duser, birden toparlanir
    by = u < 0.8f ? (int)(u * 6.2f) : 0;
    goz = (u > 0.12f && u < 0.85f) ? 1 : 0;
  }
  s.fillEllipse(cx, y - 1, 19, 2, karistir(zemin, TFT_BLACK, 90));
  s.fillEllipse(cx, y - 9 - n / 2, 12, 9 + n, KURK);            // govde
  s.fillEllipse(cx, y - 7, 7, 6 + n, BURUN);                    // gobek
  for (int i = -1; i <= 1; i += 2) {
    s.fillEllipse(cx + i * 11, y - 10, 3, 6, KURK_KOYU);        // kollar
    s.fillCircle(cx + i * 12, y - 4, 4, KURK_KOYU);             // ayak tabanlari
    s.fillCircle(cx + i * 12, y - 4, 2, BURUN);
  }
  ayiBasi(s, cx, y - 21 + by, goz, agiz);
  if (mod == AYI_SOLUKLANAN) {
    const float p = fmodf(t / 900.0f, 1.0f);                    // agzindan cikan nefes
    const uint16_t r = karistir(C_YAZI, zemin, (int)(p * 255));
    s.fillCircle(cx + 13 + (int)(p * 10), y - 17 - (int)(p * 3), 1 + (int)(p * 2.5f), r);
    s.fillCircle(cx + 17 + (int)(p * 11), y - 20 - (int)(p * 4), 1 + (int)(p * 1.5f), r);
    terDamlasi(s, cx - 13, y - 26 + (int)(fmodf(t / 1300.0f, 1.0f) * 10));
  } else if (mod == AYI_UYUKLAYAN && goz) {
    const float f = fmodf(t / 2000.0f, 1.0f);
    const int zx = cx + 13 + (int)(f * 8), zy = y - 22 - (int)(f * 6), b = 4 + (int)(f * 2);
    const uint16_t r = karistir(C_MAVI, zemin, (int)(f * 180));
    s.drawFastHLine(zx, zy - b, b, r); s.drawLine(zx + b - 1, zy - b, zx, zy, r); s.drawFastHLine(zx, zy, b, r);
  }
}

// Kaynak yapan maskeli ayi (HAZIR). Arada maskesini kaldirip isine bakar. cx: orta, y: zemin
static void kaynakciAyi(LGFX_Sprite &s, int cx, int y, uint16_t zemin)
{
  static const uint16_t MASKE = rgb(0x4B, 0x55, 0x66), MASKE_KOYU = rgb(0x2C, 0x33, 0x40), CAM = rgb(0x12, 0x3A, 0x2E),
                        ONLUK = rgb(0x3B, 0x5C, 0x8F), ELDIVEN = rgb(0xE0, 0x9A, 0x3C), DEMIR = rgb(0x7D, 0x8A, 0x9E);
  const uint32_t t = millis(), kare = t / 200, e = t % 6000;
  const bool kaynak = e < 4200;                                   // 4.2 sn kaynak, 1.8 sn bakma
  const bool maskeAcik = e >= 4600 && e < 5700;
  uint32_t r = kare * 2654435761u;                                // kareye gore degisen rastgele sayi
  const bool parlak = kaynak && ((r >> 13) & 3) != 0;
  const int ax = cx - 11, by = y - 20 + (kaynak ? (int)((r >> 9) & 1) : 0);   // ayi solda, kaynak yaparken hafif titrer
  const int px = cx + 15, py = y - 10;                            // ark noktasi

  s.fillEllipse(cx, y - 1, 27, 2, karistir(zemin, TFT_BLACK, 90));
  // is parcasi: iki demir, ortasinda sicak dikis
  s.fillRect(cx + 6, y - 9, 21, 4, DEMIR);
  s.drawFastHLine(cx + 6, y - 9, 21, C_SOLUK);
  s.fillRect(cx + 9, y - 5, 3, 4, MASKE);
  s.fillRect(cx + 21, y - 5, 3, 4, MASKE);
  s.fillRect(px - 4, y - 9, 8, 2, kaynak ? C_SARI : C_TURUNCU);

  for (int i = -1; i <= 1; i += 2) s.fillEllipse(ax + i * 6, y - 3, 4, 3, KURK_KOYU);
  s.fillEllipse(ax, y - 9, 10, 8, KURK);
  s.fillRoundRect(ax - 6, y - 12, 13, 10, 2, ONLUK);              // onluk
  s.fillEllipse(ax - 9, y - 9, 3, 5, KURK_KOYU);                  // sol kol

  if (maskeAcik) {
    ayiBasi(s, ax, by, (e % 1000) < 200 ? 1 : 0, 0);
    s.drawPixel(ax - 2, by + 3, KURK_KOYU); s.drawPixel(ax + 2, by + 3, KURK_KOYU);   // gulumser
    s.fillRoundRect(ax - 9, by - 13, 19, 7, 3, MASKE);            // yukari kalkmis maske
    s.drawFastHLine(ax - 7, by - 7, 15, MASKE_KOYU);
  } else {
    for (int i = -1; i <= 1; i += 2) { s.fillCircle(ax + i * 7, by - 6, 3, KURK_KOYU); s.fillCircle(ax + i * 7, by - 6, 1, BURUN); }
    s.fillEllipse(ax, by, 9, 8, KURK);
    s.fillRoundRect(ax - 7, by - 6, 17, 16, 4, MASKE);            // maske
    s.drawRoundRect(ax - 7, by - 6, 17, 16, 4, MASKE_KOYU);
    s.fillRect(ax - 4, by - 3, 12, 5, parlak ? karistir(CAM, C_MAVI, 170) : CAM);
    if (parlak) s.drawLine(ax + 3, by - 2, ax + 6, by, C_YAZI);   // camda arkin yansimasi
  }

  // sag kol, eldiven ve torc
  const int ey = kaynak ? y - 14 : y - 12, ex = kaynak ? cx + 7 : cx + 3;
  for (int k = 0; k < 4; k++) s.drawLine(ax + 7, y - 13 + k, ex, ey + k - 1, KURK_KOYU);
  if (kaynak) { s.drawLine(ex + 1, ey - 1, px - 2, py - 1, MASKE_KOYU); s.drawLine(ex + 1, ey, px - 2, py, C_PASIF); }
  else        { s.drawLine(ex + 1, ey, ex + 7, ey - 5, C_PASIF); s.drawLine(ex + 1, ey - 1, ex + 7, ey - 6, MASKE_KOYU); }
  s.fillCircle(ex, ey, 3, ELDIVEN);

  if (kaynak) {
    if (parlak) s.fillCircle(px, py, 5, karistir(zemin, C_MAVI, 110));
    s.fillCircle(px, py, parlak ? 3 : 1, parlak ? C_MAVI : C_SARI);
    s.fillCircle(px, py, 1, TFT_WHITE);
    if (parlak) { s.drawFastHLine(px - 6, py, 13, C_YAZI); s.drawFastVLine(px, py - 6, 10, C_YAZI); }
    for (int i = 0; i < 7; i++) {                                 // sicrayan kivilcimlar
      r = r * 1664525u + 1013904223u;
      const int kx = px - 9 + (int)((r >> 24) % 23), ky = py - 2 - (int)((r >> 16) % 15);
      const uint16_t kr = (r >> 12) & 1 ? C_SARI : C_TURUNCU;
      s.drawPixel(kx, ky, kr);
      s.drawPixel(kx + (kx < px ? -1 : 1), ky + 1, kr);
    }
  } else {                                                        // biten isten tuten duman
    const float f = fmodf(t / 1500.0f, 1.0f);
    s.fillCircle(px + (int)(2 * sinf(f * 6.28f)), py - 3 - (int)(f * 14), 1 + (int)(f * 2), karistir(C_SOLUK, zemin, 70 + (int)(f * 180)));
  }
}

// Olu taklidi yapan ayi (uc takili degil): sirtustu yatar, dili disarida. Sinek burnuna konunca ayagi seyirir,
// arada tek gozunu acip "gittiler mi" diye bakar. cx: orta, y: zemin
static void oluAyi(LGFX_Sprite &s, int cx, int y, uint16_t zemin)
{
  const uint32_t t = millis(), e = t % 8000;
  const bool bakiyor = e >= 5400 && e < 7200;                     // tek goz acik
  const bool kondu = e >= 2600 && e < 4200;                       // sinek burunda
  const int seyir = (kondu && e >= 3300 && ((e / 90) & 1)) ? 1 : 0;   // sinek gidiklayinca ayak titrer
  const int hx = cx - 19, hy = y - 11, bx = cx + 10;

  s.fillEllipse(cx, y - 1, 32, 2, karistir(zemin, TFT_BLACK, 90));            // golge
  s.fillCircle(bx + 19, y - 5, 3, KURK_KOYU);                                 // kuyruk
  static const int8_t BX[4] = { -8, -2, 8, 14 }, BY[4] = { -28, -25, -28, -25 };
  for (int i = 1; i < 4; i += 2) {                                            // arkadaki bacaklar
    const int px = bx + BX[i], py = y + BY[i];
    s.fillRect(px - 2, py, 5, 12, KURK_KOYU);
    s.fillCircle(px, py, 3, KURK_KOYU);
  }
  s.fillEllipse(bx, y - 9, 19, 8, KURK);                                      // govde, gobek yukarida
  s.fillEllipse(bx + 2, y - 13, 12, 4, BURUN);
  for (int i = 0; i < 4; i += 2) {                                            // ondeki bacaklar havada
    const int px = bx + BX[i] + (i == 2 ? seyir : 0), py = y + BY[i];
    s.fillRect(px - 3, py, 7, 15, KURK);
    s.fillCircle(px, py, 4, KURK_KOYU);
    s.fillCircle(px, py, 2, BURUN);
  }
  for (int i = -1; i <= 1; i += 2) {                                          // yana yatmis bas: kulaklar solda
    s.fillCircle(hx - 7, hy + i * 7, 3, KURK_KOYU);
    s.fillCircle(hx - 7, hy + i * 7, 1, BURUN);
  }
  s.fillEllipse(hx, hy, 9, 10, KURK);
  s.fillEllipse(hx + 4, hy, 4, 5, BURUN);
  s.fillEllipse(hx + 2, hy, 1, 2, SIYAH);                                     // burun
  s.fillRect(hx + 5, hy - 1, 2, 4, SIYAH);                                    // agiz ve sarkan dil
  s.fillRect(hx + 5, hy + 3, 3, 5, C_PEMBE);
  s.drawPixel(hx + 6, hy + 8, C_PEMBE);
  for (int i = -1; i <= 1; i += 2) {                                          // gozler: X
    const int gx = hx - 3, gy = hy + i * 5;
    if (i < 0 && bakiyor) {
      s.fillCircle(gx, gy, 2, TFT_WHITE);
      const int bak = e < 5900 ? -1 : e < 6400 ? 1 : 0;                       // sola, saga, sana
      s.fillRect(gx + bak, gy - 1, 2, 2, SIYAH);
    } else {
      s.drawLine(gx - 2, gy - 2, gx + 2, gy + 2, SIYAH);
      s.drawLine(gx - 2, gy + 2, gx + 2, gy - 2, SIYAH);
    }
  }
  if (e < 5200) {                                                             // sinek: gelir, burna konar, kacar
    float sx = hx + 2, sy = hy - 3;
    if (!kondu) {
      const float u = e < 2600 ? 1 - e / 2600.0f : (e - 4200) / 1000.0f;
      sx += u * 46 + 5 * sinf(e / 130.0f) * min(1.0f, u * 4);
      sy -= u * 16 + 4 * sinf(e / 90.0f) * min(1.0f, u * 4);
      sy = max(sy, (float)(y - 34));
    }
    const int ix = (int)sx, iy = (int)sy;
    s.fillRect(ix, iy, 2, 2, C_YAZI);
    if (!kondu && ((t / 60) & 1)) { s.drawPixel(ix - 1, iy - 1, C_SOLUK); s.drawPixel(ix + 2, iy - 1, C_SOLUK); }
  }
}

// 3x5 minik yazi (gazete mansetinde kullanilir): sadece K A P L I harfleri
static void minikYazi(LGFX_Sprite &s, const char *t, int x, int y, uint16_t renk)
{
  for (; *t; t++) {
    const uint16_t h = *t == 'K' ? 0b101101110101101 : *t == 'A' ? 0b010101111101101 : *t == 'P' ? 0b110101110100100
                     : *t == 'L' ? 0b100100100100111 : 0;
    const int g = *t == 'I' ? 1 : 3;
    if (g == 1) s.drawFastVLine(x, y, 5, renk);
    else for (int i = 0; i < 15; i++) if (h & (0x4000 >> i)) s.drawPixel(x + i % 3, y + i / 3, renk);
    x += g + 1;
  }
}

// Gazete okuyan ayi (KAPALI). Gozleri satirlari izler, arada sayfa cevirir, gazetenin ustunden bakar. cx: orta, y: zemin
static void gazeteAyi(LGFX_Sprite &s, int cx, int y, uint16_t zemin)
{
  static const uint16_t KAGIT = rgb(0xE9, 0xE4, 0xD6), KAGIT_KOYU = rgb(0xC4, 0xBD, 0xA9), YAZI = rgb(0x6E, 0x6A, 0x60),
                        KUMAS = rgb(0x8E, 0x2F, 0x3C), KUMAS_KOYU = rgb(0x6B, 0x20, 0x2C);
  const uint32_t e = millis() % 9000;
  const bool bakiyor = e >= 6000 && e < 7600;                     // gazeteyi indirip sana bakar
  const bool ceviriyor = e >= 3600 && e < 4200;
  const int in = bakiyor ? 4 : 0;

  s.fillEllipse(cx, y - 1, 30, 2, karistir(zemin, TFT_BLACK, 90));
  s.fillRoundRect(cx - 19, y - 27, 39, 25, 7, KUMAS_KOYU);        // koltugun arkasi
  s.fillRoundRect(cx - 17, y - 25, 35, 20, 6, KUMAS);
  for (int i = -1; i <= 1; i += 2) {                              // ayaklar, asagida sallanir
    const int ay = (i > 0 && ((e / 500) % 4) == 0) ? 1 : 0;
    s.fillEllipse(cx + i * 7, y - 3 - ay, 4, 3, KURK_KOYU);
    s.fillCircle(cx + i * 7, y - 3 - ay, 1, BURUN);
  }
  const int bx = cx, by = y - 24;                                 // bas
  for (int i = -1; i <= 1; i += 2) {
    s.fillCircle(bx + i * 7, by - 6, 3, KURK_KOYU);
    s.fillCircle(bx + i * 7, by - 6, 1, BURUN);
  }
  s.fillEllipse(bx, by, 9, 8, KURK);
  s.fillEllipse(bx, by + 3, 5, 4, BURUN);
  s.fillEllipse(bx, by + 1, 2, 1, SIYAH);
  const bool kirp = (e % 2900) > 2760;                            // goz kirpar
  const int okur = bakiyor ? 0 : (int)((e / 260) % 4) - 1;        // satir boyunca kayan bakis
  for (int i = -1; i <= 1; i += 2) {
    const int gx = bx + i * 5;
    if (kirp) { s.drawFastHLine(gx - 1, by - 2, 3, SIYAH); continue; }
    s.fillRect(gx - 1, by - 4, 3, 3, TFT_WHITE);
    s.fillRect(gx + (okur < 0 ? -1 : okur > 1 ? 1 : 0), by - (bakiyor ? 4 : 3), 1, 2, SIYAH);
    s.drawRect(gx - 2, by - 5, 5, 5, C_SOLUK);                    // okuma gozlugu
  }
  s.drawPixel(bx, by - 3, C_SOLUK); s.drawPixel(bx - 1, by - 3, C_SOLUK); s.drawPixel(bx + 1, by - 3, C_SOLUK);

  for (int i = -1; i <= 1; i += 2) s.fillRoundRect(cx + (i < 0 ? -25 : 17), y - 13, 9, 12, 3, KUMAS_KOYU);   // koltuk kollari

  const int gy = y - 20 + in;                                     // gazete: iki sayfa, ortasi katli
  const int gh = 16 - in;
  s.fillRect(cx - 17, gy, 17, gh, KAGIT);
  s.fillRect(cx, gy + 1, 17, gh - 1, KAGIT);
  s.drawFastVLine(cx - 1, gy, gh, KAGIT_KOYU);
  s.drawFastVLine(cx, gy + 1, gh - 1, KAGIT_KOYU);
  minikYazi(s, "KAPALI", cx - 10, gy + 2, C_KIRMIZI);
  for (int i = 9; i < gh - 1; i += 2) {                           // satirlar
    s.drawFastHLine(cx - 15, gy + i, i == 9 ? 12 : 11, YAZI);
    if (i < 13) s.drawFastHLine(cx + 9, gy + i, 6, YAZI);
    else        s.drawFastHLine(cx + 2, gy + i, 13, YAZI);
  }
  s.fillRect(cx + 2, gy + 9, 5, min(3, gh - 10), KAGIT_KOYU);     // resim
  if (ceviriyor) {                                                // sayfa sagdan sola doner
    const float f = (e - 3600) / 600.0f;
    const int w = (int)(17 * cosf(f * 3.1416f));
    const int sx = w > 0 ? cx : cx + w, sw = abs(w);
    s.fillRect(sx, gy - 1, sw, gh, TFT_WHITE);
    if (sw > 6) for (int i = 3; i < gh - 2; i += 3) s.drawFastHLine(sx + 2, gy + i, sw - 4, KAGIT_KOYU);
  }
  for (int i = -1; i <= 1; i += 2) s.fillEllipse(cx + i * 17, gy + gh - 5, 2, 3, KURK_KOYU);   // patiler
}

// Duruma uygun ayiyi cizer. cx: orta, y: zemin; en fazla 72 x 35 piksel
static void ayiCiz(LGFX_Sprite &s, Ayi a, int cx, int y, uint16_t zemin)
{
  if (a == AYI_KIS_UYKUSU)  uyuyanAyi(s, cx - 33, y, zemin);
  else if (a == AYI_HALTER) halterAyi(s, cx, y, zemin);
  else if (a == AYI_KAYNAKCI) kaynakciAyi(s, cx, y, zemin);
  else if (a == AYI_OLU_TAKLIDI) oluAyi(s, cx, y, zemin);
  else if (a == AYI_GAZETE) gazeteAyi(s, cx, y, zemin);
  else if (a != AYI_YOK)    oturanAyi(s, cx, y, zemin, a);
}

// "KIS" -> "KIŞ": yazi tipinde Turkce harf yok, S'nin altina kuyrugunu cizer. x, y: yazinin sol ortasi
static void kisKuyrugu(LGFX_Sprite &s, int x, int y, uint16_t renk)
{
  s.drawPixel(x + 14, y + 4, renk);
  s.drawPixel(x + 15, y + 5, renk);
  s.drawPixel(x + 14, y + 6, renk);
}

static void kartCiz(int k)
{
  LGFX_Sprite &s = sKart[k];
  const Kutu &b = K_KART[k];
  KanalGor g = kanalOku(k);
  uint16_t renk = KANAL_RENK[k];

  s.fillScreen(C_ARKA);
  s.fillRoundRect(0, 0, b.w, b.h, 12, C_KART);
  s.drawRoundRect(0, 0, b.w, b.h, 12, g.acik ? renk : C_CIZGI);
  s.drawRoundRect(1, 1, b.w - 2, b.h - 2, 11, g.acik ? renk : C_CIZGI);

  // kanal adi
  s.setTextDatum(textdatum_t::top_left);
  s.setFont(&fonts::FreeSansBold9pt7b);
  s.setTextColor(renk);
  s.setTextSize(k == 2 ? 0.72f : 0.8f);
  s.drawString(KANAL_AD[k], 8, 8);
  s.setTextSize(1);

  // buyuk sicaklik
  char t[12];
  if (!g.sicaklikVar) snprintf(t, sizeof(t), "---");
  else                snprintf(t, sizeof(t), "%d", (int)(g.sicaklik + 0.5f));
  s.setFont(&fonts::FreeSansBold24pt7b);
  s.setTextColor(C_YAZI);
  s.setTextSize(0.85f);
  s.drawString(t, 8, 26);
  int tw = s.textWidth(t);
  s.setTextSize(1);
  if (g.sicaklikVar) derece(s, 8 + tw + 6, 32, 4, renk);

  // hedef
  s.setFont(&fonts::Font2);
  s.setTextColor(C_SOLUK);
  snprintf(t, sizeof(t), "HEDEF %d", gosterHedef(k));
  s.drawString(t, 8, 66);
  // sag kenarda ok: karta dokununca ayar ekrani acilir
  s.fillTriangle(b.w - 14, 67, b.w - 14, 79, b.w - 7, 73, renk);

  // durum hapi
  s.setFont(&fonts::Font0);
  int hw = s.textWidth(g.durumYazi) + 14;
  s.fillRoundRect(8, 87, hw, 16, 8, g.durumRenk);
  s.setTextColor(hapYazi(g.durumRenk));
  s.setTextDatum(textdatum_t::middle_left);
  s.drawString(g.durumYazi, 15, 95);
  if (g.kisUykusu) kisKuyrugu(s, 15, 95, hapYazi(g.durumRenk));

  int yz = constrain(g.yuzde, 0, 100);
  if (g.ayi != AYI_YOK) {                             // guc cubugunun yerinde duruma uygun ayi
    const bool gucYaz = g.ayi == AYI_HALTER || g.ayi == AYI_KAYNAKCI;
    if (gucYaz) {                                     // isinirken ve calisirken guc yuzdesi yaninda yazar
      snprintf(t, sizeof(t), "%d%%", yz);
      s.setTextColor(C_SOLUK);
      s.setTextDatum(textdatum_t::middle_right);
      s.drawString(t, b.w - 6, 134);
    }
    ayiCiz(s, g.ayi, gucYaz ? 36 : 47, 139, C_KART);
  } else {
  // guc cubugu
  int cw = b.w - 16 - 30;
  s.fillRoundRect(8, 111, cw, 6, 3, C_CIZGI);
  if (yz > 0) s.fillRoundRect(8, 111, max(6, cw * yz / 100), 6, 3, renk);
  snprintf(t, sizeof(t), "%d%%", yz);
  s.setTextColor(C_SOLUK);
  s.setTextDatum(textdatum_t::middle_right);
  s.drawString(t, b.w - 6, 114);
  }

  // sicak hava: ayarli fan hizi
  if (k == 2) {
    snprintf(t, sizeof(t), "FAN %d%%", shFan);
    s.setTextDatum(textdatum_t::middle_left);
    s.drawString(t, 8, 127);
  }

  // acma/kapama: calisiyorsa kanal renginde, duruyorsa gri, uc yoksa soluk
  const int gx = b.w / 2, gy = 165;
  bool kilitli = baslatKilitli(g);
  uint16_t cerceve = kilitli ? C_CIZGI : (g.acik ? renk : C_PASIF);
  s.drawFastHLine(10, 141, b.w - 20, C_CIZGI);
  s.fillSmoothCircle(gx, gy, 18, cerceve);
  s.fillSmoothCircle(gx, gy, 16, g.acik ? karistir(C_KART, renk, 60) : C_KART);
  gucSimgesi(s, gx, gy + 1, 8, kilitli ? C_CIZGI : (g.acik ? renk : C_SOLUK));

  s.pushSprite(b.x, b.y);
}

static void dugme(LGFX_Sprite &s, const Kutu &k, int ox, int oy, uint16_t zemin, uint16_t kenar)
{
  s.fillRoundRect(k.x - ox, k.y - oy, k.w, k.h, 10, zemin);
  if (kenar != zemin) {
    s.drawRoundRect(k.x - ox, k.y - oy, k.w, k.h, 10, kenar);
    s.drawRoundRect(k.x - ox + 1, k.y - oy + 1, k.w - 2, k.h - 2, 9, kenar);
  }
}

// Baslat/durdur (kanal ekrani): dolu renk yerine ince cerceve
static void basDurDugme(LGFX_Sprite &s, const Kutu &k, const KanalGor &g)
{
  bool kilitli = baslatKilitli(g);
  uint16_t renk  = kilitli ? C_PASIF : (g.acik ? C_KIRMIZI : C_YESIL);
  uint16_t zemin = kilitli ? C_ARKA  : karistir(C_ARKA, renk, 40);
  s.fillSmoothRoundRect(k.x, k.y, k.w, k.h, k.h / 2, renk);
  s.fillSmoothRoundRect(k.x + 2, k.y + 2, k.w - 4, k.h - 4, k.h / 2 - 2, zemin);
  const char *yazi = kilitli ? "UC YOK" : (g.acik ? "DURDUR" : "BASLAT");
  s.setFont(&fonts::FreeSansBold9pt7b);
  s.setTextSize(1);
  s.setTextColor(renk);
  s.setTextDatum(textdatum_t::middle_left);
  int tw = s.textWidth(yazi), cy = k.y + k.h / 2;
  int x0 = k.x + (k.w - tw - 28) / 2;
  gucSimgesi(s, x0 + 9, cy, 8, renk);
  s.drawString(yazi, x0 + 28, cy);
}

// + veya - dugmesi (kanal ekrani)
static void artiEksi(LGFX_Sprite &s, const Kutu &k, bool arti, uint16_t renk)
{
  dugme(s, k, 0, 0, C_KART, C_CIZGI);
  int cx = k.x + k.w / 2, cy = k.y + k.h / 2;
  s.fillRect(cx - 17, cy - 3, 34, 6, renk);
  if (arti) s.fillRect(cx - 3, cy - 17, 6, 34, renk);
}

static void geriOku(LGFX_Sprite &s)
{
  dugme(s, K_GERI, 0, 0, C_KART, C_CIZGI);
  int gx = K_GERI.x + K_GERI.w / 2, gy = K_GERI.y + K_GERI.h / 2;
  s.fillTriangle(gx - 17, gy, gx - 2, gy - 13, gx - 2, gy + 13, C_YAZI);
  s.fillRect(gx - 3, gy - 4, 20, 8, C_YAZI);
}

static void kanalCiz()
{
  LGFX_Sprite &s = sKanal;
  KanalGor g = kanalOku(secili);
  uint16_t renk = KANAL_RENK[secili];
  char t[32];
  s.fillScreen(C_ARKA);

  geriOku(s);

  // ad + durum
  s.setFont(&fonts::FreeSansBold9pt7b);
  s.setTextDatum(textdatum_t::middle_left);
  s.setTextColor(renk);
  s.drawString(KANAL_AD[secili], 80, 17);
  s.setFont(&fonts::Font0);
  if (g.hata[0]) {
    s.setTextColor(C_KIRMIZI);
    s.drawString(g.hata, 80, 38);
  } else {
    int hw = s.textWidth(g.durumYazi) + 14;
    s.fillRoundRect(80, 30, hw, 16, 8, g.durumRenk);
    s.setTextColor(hapYazi(g.durumRenk));
    s.drawString(g.durumYazi, 87, 38);
    if (g.kisUykusu) kisKuyrugu(s, 87, 38, hapYazi(g.durumRenk));
  }
  // simdiki sicaklik
  if (g.sicaklikVar) snprintf(t, sizeof(t), "%d", (int)(g.sicaklik + 0.5f));
  else               snprintf(t, sizeof(t), "---");
  s.setFont(&fonts::FreeSansBold18pt7b);
  s.setTextDatum(textdatum_t::middle_right);
  s.setTextColor(C_YAZI);
  s.drawString(t, 302, 20);
  if (g.sicaklikVar) derece(s, 308, 11, 4, renk);

  const int orta = 160;
  s.setTextDatum(textdatum_t::middle_center);
  snprintf(t, sizeof(t), "%d", gosterHedef(secili));
  if (secili < 2) {
    artiEksi(s, K_H_EKSI, false, renk);
    artiEksi(s, K_H_ARTI, true,  renk);
    s.setFont(&fonts::Font2);
    s.setTextColor(C_SOLUK);
    s.drawString("HEDEF", orta, 74);
    s.setFont(&fonts::FreeSansBold24pt7b);
    s.setTextSize(1.15f);
    s.setTextColor(C_YAZI);
    s.drawString(t, orta, 116);
    s.setTextSize(1);
    s.setFont(&fonts::Font0);
    s.setTextColor(C_SOLUK);
    snprintf(t, sizeof(t), "GUC %d%%", constrain(g.yuzde, 0, 100));
    if (g.ayi == AYI_YOK) s.drawString(t, orta, 162);
    else {
      const bool gucYaz = g.ayi == AYI_HALTER || g.ayi == AYI_KAYNAKCI;
      ayiCiz(s, g.ayi, gucYaz ? orta - 12 : orta, 180, C_ARKA);
      if (gucYaz) { snprintf(t, sizeof(t), "%d%%", constrain(g.yuzde, 0, 100)); s.drawString(t, orta + 32, 174); }
    }
  } else {
    bool sinirli = hedef[2] > shHedefSiniri(shFan);
    artiEksi(s, K_S_EKSI, false, renk);
    artiEksi(s, K_S_ARTI, true,  renk);
    s.setFont(&fonts::FreeSansBold24pt7b);
    s.setTextSize(0.9f);
    s.setTextColor(C_YAZI);
    s.drawString(t, orta, 90);
    s.setTextSize(1);
    s.setFont(&fonts::Font0);
    s.setTextColor(sinirli ? C_SARI : C_SOLUK);
    s.drawString(sinirli ? "AZ HAVA SINIRI" : "SICAKLIK", orta, 61);

    artiEksi(s, K_F_EKSI, false, C_MAVI);
    artiEksi(s, K_F_ARTI, true,  C_MAVI);
    s.setTextColor(C_SOLUK);
    s.drawString("FAN HIZI", orta, 127);
    snprintf(t, sizeof(t), "%d%%", shFan);
    s.setFont(&fonts::FreeSansBold18pt7b);
    s.setTextColor(C_YAZI);
    s.drawString(t, orta, 154);
  }
  basDurDugme(s, K_D_BD, g);
  sayfaBas(s);
}

static void baslikCiz()
{
  LGFX_Sprite &s = sBaslik;
  s.fillScreen(C_ARKA);

  // herhangi bir kanalda hata var mi
  const char *hata = "";
  for (int k = 0; k < 3; k++) { KanalGor g = kanalOku(k); if (g.hata[0]) { hata = g.hata; break; } }

  const int oy = K_BASLIK.y, ox = K_BASLIK.x, my = K_BASLIK.h / 2;
  s.fillCircle(4, my, 4, hata[0] ? C_KIRMIZI : C_YESIL);
  s.setTextDatum(textdatum_t::middle_left);
  if (hata[0]) {
    s.setFont(&fonts::Font2);
    if (s.textWidth(hata) > K_EMME.x - ox - 16) s.setFont(&fonts::Font0);   // sigmazsa kucuk yazi
    s.setTextColor(C_KIRMIZI);
    s.drawString(hata, 12, my);
  } else {
    s.setFont(&fonts::FreeSansBold9pt7b);
    s.setTextSize(0.8f);
    s.setTextColor(C_SOLUK);
    s.drawString(adsVarMi() ? "HAVYA ISTASYONU" : "ADS1115 YOK!", 14, my);
    s.setTextSize(1);
  }

  // ekran uykusu dugmesi (hata yazisi varken yeri yaziya kalir; havya calisirken soluk)
  if (!hata[0]) {
    dugme(s, K_UYKU, ox, oy, C_KART, C_KART);
    const int ux = K_UYKU.x - ox + K_UYKU.w / 2;
    s.fillSmoothCircle(ux - 1, my, 9, calisanVar() ? C_PASIF : C_SARI);
    s.fillSmoothCircle(ux + 4, my - 3, 8, C_KART);
  }

  // ayar dugmesi
  dugme(s, K_AYAR, ox, oy, C_KART, C_KART);
  s.setFont(&fonts::Font0);
  s.setTextColor(C_SOLUK);
  s.setTextDatum(textdatum_t::middle_center);
  s.drawString("AYAR", K_AYAR.x - ox + K_AYAR.w / 2, my);

  // emme fani: dokundukca OTO > ACIK > KAPALI; cerceve yesilse fan calisiyor
  EmmeMod m = emmeModu();
  bool calisiyor = emmeAcikMi();
  dugme(s, K_EMME, ox, oy, calisiyor ? C_KOYU_Y : C_KART, calisiyor ? C_YESIL : C_CIZGI);
  s.setTextColor(calisiyor ? C_YESIL : C_SOLUK);
  int ex = K_EMME.x - ox + K_EMME.w / 2;
  s.drawString("EMME", ex, my - 6);
  s.drawString(m == EMME_OTO ? "OTO" : (m == EMME_ACIK ? "ACIK" : "KAPALI"), ex, my + 7);

  s.pushSprite(K_BASLIK.x, K_BASLIK.y);
}

static void anaCiz()
{
  isBasla(IS_BASLIK);
  baslikCiz();
  for (int k = 0; k < 3; k++) { isBasla(IS_KART); kartCiz(k); }
  isBitir();
}

static void ayarDugmesi(LGFX_Sprite &s, const Kutu &k, const char *yazi, uint16_t kenar, uint16_t yaziRenk)
{
  dugme(s, k, 0, 0, C_KART, kenar);
  s.setFont(&fonts::Font2);
  s.setTextColor(yaziRenk);
  s.setTextDatum(textdatum_t::middle_center);
  s.drawString(yazi, k.x + k.w / 2, k.y + k.h / 2);
}

static void sayfaBasi(LGFX_Sprite &s, const char *baslik, uint16_t renk)
{
  s.fillScreen(C_ARKA);
  geriOku(s);
  s.setFont(&fonts::FreeSansBold9pt7b);
  s.setTextSize(1);
  s.setTextDatum(textdatum_t::middle_left);
  s.setTextColor(renk);
  s.drawString(baslik, 80, 26);
}

static void ayarCiz()
{
  LGFX_Sprite &s = sKanal;
  sayfaBasi(s, "AYARLAR", C_SOLUK);
  s.setFont(&fonts::Font0);
  s.setTextDatum(textdatum_t::middle_right);
  if (ayarMesaj[0] && millis() - ayarMesajZaman < 3000) {
    s.setTextColor(C_YESIL);
    s.drawString(ayarMesaj, 312, 26);
  } else {
    s.setTextColor(adsVarMi() ? C_SOLUK : C_KIRMIZI);
    s.drawString(adsVarMi() ? "ADS1115 OK" : "ADS1115 YOK", 312, 26);
  }
  // Karttaki yazilimin derlenme tarihi: yukleme tuttu mu buradan anlasilir
  char surum[48];
  snprintf(surum, sizeof surum, "SURUM %d  %s %.5s", SURUM, __DATE__, __TIME__);
  s.setTextColor(C_SOLUK);
  s.drawString(surum, 312, 40);
  const bool ritim = ritimModuAcik();
  ayarDugmesi(s, K_A_RITIM, ritim ? "RITIM MODU: ACIK" : "RITIM MODU: KAPALI", ritim ? C_YESIL : C_CIZGI, ritim ? C_YESIL : C_YAZI);
  char guc[16];
  snprintf(guc, sizeof guc, "GUC: %%%d", gucSiniri());
  const bool yuksek = gucSiniri() > GUC_UYARI;
  ayarDugmesi(s, K_A_GUC, guc, yuksek ? C_KIRMIZI : C_TURUNCU, yuksek ? C_KIRMIZI : C_YAZI);
  ayarDugmesi(s, K_A_KALIB,   "KALIBRASYON",      C_MAVI,  C_YAZI);
  ayarDugmesi(s, K_A_GUNC,    "GUNCELLE",         C_YESIL, C_YAZI);
  ayarDugmesi(s, K_A_SIFIRLA, "HATALARI SIFIRLA", C_CIZGI, C_YAZI);
  ayarDugmesi(s, K_A_DOKUNMA, "DOKUNMATIK AYARI", C_CIZGI, C_YAZI);
  ayarDugmesi(s, K_A_KAYDET,  "AYARLARI KAYDET",  C_CIZGI, C_YAZI);
  sayfaBas(s);
}

// ---------------------------------------------------------------------
//  Kalibrasyon sayfalari
// ---------------------------------------------------------------------
static void kalMesajYaz(const char *m, bool iyi)
{
  snprintf(kalMesaj, sizeof(kalMesaj), "%s", m);
  kalMesajIyi = iyi;
  kalMesajZaman = millis();
}

// 1) Hangi kanal
static void kalSecCiz()
{
  LGFX_Sprite &s = sKanal;
  sayfaBasi(s, "KALIBRASYON", C_MAVI);
  for (int k = 0; k < 3; k++) {
    const Kutu &b = K_KS[k];
    dugme(s, b, 0, 0, C_KART, C_CIZGI);
    s.setFont(&fonts::FreeSansBold9pt7b);
    s.setTextDatum(textdatum_t::middle_left);
    s.setTextColor(KANAL_RENK[k]);
    s.drawString(KANAL_AD[k], b.x + 16, b.y + b.h / 2);
    int n = 0;
    for (int i = 0; i < KAL_NOKTA_SAYISI; i++) if (kalOku(k + 1, i).var) n++;
    char t[24];
    if (n) snprintf(t, sizeof(t), "%d/3 NOKTA", n); else snprintf(t, sizeof(t), "FABRIKA AYARI");
    s.setFont(&fonts::Font2);
    s.setTextDatum(textdatum_t::middle_right);
    s.setTextColor(n ? C_YESIL : C_SOLUK);
    s.drawString(t, b.x + b.w - 30, b.y + b.h / 2);
    int ox = b.x + b.w - 18, oy = b.y + b.h / 2;
    s.fillTriangle(ox, oy - 7, ox, oy + 7, ox + 8, oy, KANAL_RENK[k]);
  }
  sayfaBas(s);
}

// 2) Hangi nokta
static void kalNoktaCiz()
{
  LGFX_Sprite &s = sKanal;
  uint16_t renk = KANAL_RENK[kalKanal];
  char t[40];
  snprintf(t, sizeof(t), "%s", KANAL_AD[kalKanal]);
  sayfaBasi(s, t, renk);
  s.setFont(&fonts::Font0);
  s.setTextDatum(textdatum_t::middle_right);
  s.setTextColor(C_SOLUK);
  s.drawString("KALIBRASYON", 312, 26);

  for (int i = 0; i < KAL_NOKTA_SAYISI; i++) {
    const Kutu &b = K_KN[i];
    KalNokta n = kalOku(kalKanal + 1, i);
    dugme(s, b, 0, 0, C_KART, n.var ? C_YESIL : C_CIZGI);
    s.setTextDatum(textdatum_t::middle_center);
    snprintf(t, sizeof(t), "%d", KAL_NOKTA[i]);
    s.setFont(&fonts::FreeSansBold18pt7b);
    s.setTextColor(C_YAZI);
    s.drawString(t, b.x + b.w / 2, b.y + 36);
    s.setFont(&fonts::Font2);
    if (n.var) {
      int fark = (int)lroundf(n.gercek - n.ham);
      snprintf(t, sizeof(t), "FARK %s%d", fark > 0 ? "+" : "", fark);
      s.setTextColor(C_YESIL);
    } else {
      snprintf(t, sizeof(t), "OLC");
      s.setTextColor(renk);
    }
    s.drawString(t, b.x + b.w / 2, b.y + 74);
  }
  bool onay = kalFabZaman && millis() - kalFabZaman < 3000;
  Kutu fab = K_KN_FAB;
  if (kalKanal == 2) ayarDugmesi(s, K_KN_OTO, "OTO PID", C_MAVI, C_YAZI);
  else             { fab.x = 6; fab.w = 308; }
  ayarDugmesi(s, fab, onay ? "EMIN MISIN? DOKUN" : "FABRIKA AYARI", onay ? C_KIRMIZI : C_CIZGI, onay ? C_KIRMIZI : C_SOLUK);

  s.setFont(&fonts::Font2);
  s.setTextDatum(textdatum_t::middle_center);
  if (kalMesaj[0] && millis() - kalMesajZaman < 4000) {
    s.setTextColor(kalMesajIyi ? C_YESIL : C_SARI);
    s.drawString(kalMesaj, 160, 223);
  } else {
    s.setTextColor(C_SOLUK);
    s.drawString("Noktaya dokun, cihaz isinir", 160, 223);
  }
  sayfaBas(s);
}

// 3) Isit, bekle, olculen degeri gir
static void kalOlcCiz()
{
  LGFX_Sprite &s = sKanal;
  uint16_t renk = KANAL_RENK[kalKanal];
  KanalGor g = kanalOku(kalKanal);
  char t[32];
  snprintf(t, sizeof(t), "%s", KANAL_AD[kalKanal]);
  s.fillScreen(C_ARKA);
  geriOku(s);
  s.setFont(&fonts::FreeSansBold9pt7b);
  s.setTextDatum(textdatum_t::middle_left);
  s.setTextColor(renk);
  s.drawString(t, 80, 17);
  snprintf(t, sizeof(t), "NOKTA %d", KAL_NOKTA[kalNokta]);
  s.setFont(&fonts::Font2);
  s.setTextColor(C_SOLUK);
  s.drawString(t, 80, 38);
  // istasyonun gostergesi
  s.setFont(&fonts::FreeSansBold18pt7b);
  s.setTextDatum(textdatum_t::middle_right);
  s.setTextColor(C_YAZI);
  if (g.sicaklikVar) { snprintf(t, sizeof(t), "%d", (int)(g.sicaklik + 0.5f)); derece(s, 308, 11, 4, renk); }
  else               snprintf(t, sizeof(t), "---");
  s.drawString(t, 302, 20);
  s.setFont(&fonts::Font0);
  s.setTextColor(C_SOLUK);
  s.drawString("GOSTERGE", 312, 43);

  artiEksi(s, K_H_EKSI, false, kalHazir ? renk : C_PASIF);
  artiEksi(s, K_H_ARTI, true,  kalHazir ? renk : C_PASIF);

  const int orta = 160;
  s.setTextDatum(textdatum_t::middle_center);
  s.setFont(&fonts::Font0);
  s.setTextColor(C_SOLUK);
  s.drawString("OLCTUGUN DEGER", orta, 64);
  snprintf(t, sizeof(t), "%d", (int)lroundf(kalDeger));
  s.setFont(&fonts::FreeSansBold24pt7b);
  s.setTextSize(1.1f);
  s.setTextColor(kalHazir ? C_YAZI : C_PASIF);
  s.drawString(t, orta, 100);
  s.setTextSize(1);

  // ne yapilacagi
  const char *a = "", *b = ""; uint16_t r = C_SARI;
  if (g.hata[0])                                  { a = "HATA";  b = "geri don, tekrar dene"; r = C_KIRMIZI; }
  else if (g.ucYok)                               { a = "UC TAKILI DEGIL"; }
  else if (kalStandda())                          { a = "STANDDAN KALDIR"; }
  else if (kalMesaj[0] && millis() - kalMesajZaman < 4000) { a = kalMesaj; }
  else if (kalHazir)                              { a = "SIMDI OLC,"; b = "DEGERI GIR"; r = C_YESIL; }
  else if (kalSabitBas)                           { a = "OTURMASINI"; b = "BEKLE..."; }
  else                                            { a = "ISINIYOR"; }
  s.setFont(&fonts::Font2);
  if (s.textWidth(a) > 112) s.setFont(&fonts::Font0);
  s.setTextColor(r);
  s.drawString(a, orta, 142);
  if (s.textWidth(b) > 112) s.setFont(&fonts::Font0);
  s.drawString(b, orta, 160);

  uint16_t kr = kalHazir ? C_YESIL : C_PASIF;
  s.fillSmoothRoundRect(K_KO_KAY.x, K_KO_KAY.y, K_KO_KAY.w, K_KO_KAY.h, 21, kr);
  s.fillSmoothRoundRect(K_KO_KAY.x + 2, K_KO_KAY.y + 2, K_KO_KAY.w - 4, K_KO_KAY.h - 4, 19, kalHazir ? karistir(C_ARKA, C_YESIL, 40) : C_ARKA);
  s.setFont(&fonts::FreeSansBold9pt7b);
  s.setTextColor(kr);
  s.drawString("KAYDET", orta, K_KO_KAY.y + 21);
  sayfaBas(s);
}

// Sicak hava OTO PID
static void otoCiz()
{
  LGFX_Sprite &s = sKanal;
  OtoBilgi o = otoPidBilgi();
  KanalGor g = kanalOku(2);
  char t[40];
  sayfaBasi(s, "OTO PID", C_PEMBE);
  s.setFont(&fonts::FreeSansBold18pt7b);
  s.setTextDatum(textdatum_t::middle_right);
  s.setTextColor(C_YAZI);
  snprintf(t, sizeof(t), "%d", (int)(g.sicaklik + 0.5f));
  s.drawString(t, 302, 26);
  derece(s, 308, 16, 4, C_PEMBE);

  s.setTextDatum(textdatum_t::middle_center);
  s.setFont(&fonts::FreeSansBold12pt7b);
  const char *a = "", *b = "", *c = ""; uint16_t r = C_YAZI;
  bool calisiyor = (o.durum == OTO_ISINIYOR || o.durum == OTO_OLCUYOR);
  if (o.durum == OTO_YOK)           { a = "HAZIR"; b = "Kolu eline al ya da bos yere dogrult."; c = "Yaklasik 1-3 dakika 250 derecede calisir."; }
  else if (o.durum == OTO_ISINIYOR) { a = "ISINIYOR"; b = "Kolu standa koyma, agzini kapatma."; r = C_SARI; }
  else if (o.durum == OTO_OLCUYOR)  { snprintf(t, sizeof(t), "OLCUYOR %d/%d", min(o.cevrim, OTO_CEVRIM + 1), OTO_CEVRIM + 1); a = t; b = "Sicaklik inip cikacak, normal."; r = C_SARI; }
  else if (o.durum == OTO_BITTI)    { a = "BITTI, KAYDEDILDI"; r = C_YESIL; }
  else                              { a = "IPTAL"; b = o.mesaj; c = "Eski ayarlar degismedi."; r = C_KIRMIZI; }
  s.setTextColor(r);
  s.drawString(a, 160, 88);
  s.setFont(&fonts::Font2);
  s.setTextColor(C_SOLUK);
  if (o.durum == OTO_BITTI) {
    char u[48];
    snprintf(u, sizeof(u), "P %.2f    I %.3f    D %.2f", o.pid.kp, o.pid.ki, o.pid.kd);
    s.drawString(u, 160, 122);
  } else {
    s.drawString(b, 160, 122);
    s.drawString(c, 160, 144);
  }
  Kutu k = K_KO_KAY;
  uint16_t kr = calisiyor ? C_KIRMIZI : C_YESIL;
  s.fillSmoothRoundRect(k.x, k.y, k.w, k.h, 21, kr);
  s.fillSmoothRoundRect(k.x + 2, k.y + 2, k.w - 4, k.h - 4, 19, karistir(C_ARKA, kr, 40));
  s.setFont(&fonts::FreeSansBold9pt7b);
  s.setTextColor(kr);
  s.drawString(calisiyor ? "DURDUR" : (o.durum == OTO_YOK ? "BASLAT" : "TEKRAR"), 160, k.y + 21);
  sayfaBas(s);
}

// Guc siniri: - / + ile secilir. GUC_UYARI ustunde uyari yazar, kaydederken ikinci kez onay ister
static void gucCiz()
{
  LGFX_Sprite &s = sKanal;
  const bool yuksek = gucSecim > GUC_UYARI;
  const bool degisti = gucSecim != gucSiniri();
  const bool onay = gucOnay && millis() - gucOnay < GUC_ONAY_MS;
  const uint16_t renk = yuksek ? C_KIRMIZI : C_TURUNCU;
  const int orta = 160;
  char t[32];
  sayfaBasi(s, "HAVYA GUCU", renk);
  s.setFont(&fonts::Font0);
  s.setTextDatum(textdatum_t::middle_right);
  s.setTextColor(C_SOLUK);
  snprintf(t, sizeof t, "KAYITLI %%%d", gucSiniri());
  s.drawString(t, 312, 26);

  artiEksi(s, K_H_EKSI, false, gucSecim > GUC_EN_AZ  ? renk : C_PASIF);
  artiEksi(s, K_H_ARTI, true,  gucSecim < GUC_EN_COK ? renk : C_PASIF);
  s.setTextDatum(textdatum_t::middle_center);
  snprintf(t, sizeof t, "%d%%", gucSecim);
  s.setFont(gucSecim == 100 ? &fonts::FreeSansBold18pt7b : &fonts::FreeSansBold24pt7b);
  s.setTextColor(yuksek ? C_KIRMIZI : C_YAZI);
  s.drawString(t, orta, 86);
  if (yuksek) {
    s.setFont(&fonts::FreeSansBold9pt7b);
    s.setTextColor(C_SARI);
    s.drawString("DIKKAT!", orta, 121);
    s.setFont(&fonts::Font0);
    s.drawString("SIGORTALAR", orta, 139);
    s.drawString("10A OLMALI", orta, 151);
    s.setTextColor(C_SOLUK);
    s.drawString("6A SIGORTA ATAR", orta, 168);
  } else {
    s.setFont(&fonts::Font0);
    s.setTextColor(C_SOLUK);
    s.drawString("IKI HAVYA ICIN", orta, 126);
    s.drawString("EN YUKSEK GUC", orta, 138);
  }

  const uint16_t kr = !degisti ? C_PASIF : onay ? C_KIRMIZI : yuksek ? C_SARI : C_YESIL;
  s.fillSmoothRoundRect(K_KO_KAY.x, K_KO_KAY.y, K_KO_KAY.w, K_KO_KAY.h, 21, kr);
  s.fillSmoothRoundRect(K_KO_KAY.x + 2, K_KO_KAY.y + 2, K_KO_KAY.w - 4, K_KO_KAY.h - 4, 19, degisti ? karistir(C_ARKA, kr, onay ? 110 : 40) : C_ARKA);
  s.setTextColor(onay ? C_YAZI : kr);
  if (onay) {
    s.setFont(&fonts::FreeSansBold9pt7b);
    s.drawString("EMIN MISIN?", orta, K_KO_KAY.y + 15);
    s.setFont(&fonts::Font0);
    s.drawString("ONAY ICIN TEKRAR DOKUN", orta, K_KO_KAY.y + 32);
  } else {
    s.setFont(&fonts::FreeSansBold9pt7b);
    s.drawString("KAYDET", orta, K_KO_KAY.y + 21);
  }
  sayfaBas(s);
}

// ---------------------------------------------------------------------
//  Internetten guncelleme sayfalari
// ---------------------------------------------------------------------
#define WF_SATIR 4                         // bir ekranda gorunen ag
static int  wfBas = 0;                     // listede ilk gorunen ag
static char klvAd[33], klvYazi[64];        // sifre girilen ag, yazilan sifre
static bool klvBuyuk = false, klvSimge = false;
static int  klvTus = -1;                   // son basilan tus (kisa sure parlar)
static uint32_t klvTusZaman = 0;

// Guncelleme icin kapatilmasi gereken kanal; yoksa NULL
static const char *acikKanal()
{
  if (havyaBilgi(1).calisiyor) return "ONCE HAVYA 1'I KAPAT";
  if (havyaBilgi(2).calisiyor) return "ONCE HAVYA 2'YI KAPAT";
  if (shBilgi().calisiyor)     return "ONCE SICAK HAVAYI KAPAT";
  if (shBilgi().durum == SH_SOGUYOR) return "SICAK HAVA SOGUYOR, BEKLE";
  return NULL;
}

static bool gunSayfasi() { return sayfa == S_GUNCELLE || sayfa == S_WIFI || sayfa == S_KLAVYE; }

static void buyukDugme(LGFX_Sprite &s, const Kutu &k, const char *yazi, uint16_t renk, bool dolu)
{
  s.fillSmoothRoundRect(k.x, k.y, k.w, k.h, 21, renk);
  s.fillSmoothRoundRect(k.x + 2, k.y + 2, k.w - 4, k.h - 4, 19, dolu ? karistir(C_ARKA, renk, 40) : C_ARKA);
  s.setFont(&fonts::FreeSansBold9pt7b);
  s.setTextDatum(textdatum_t::middle_center);
  s.setTextColor(renk);
  s.drawString(yazi, k.x + k.w / 2, k.y + k.h / 2);
}

// Wi-Fi sinyal cubuklari (x: sol, y: en kisa cubugun ustu)
static void sinyalCiz(LGFX_Sprite &s, int x, int y, int guc)
{
  const int cubuk = guc > -55 ? 4 : guc > -67 ? 3 : guc > -78 ? 2 : 1;
  for (int c = 0; c < 4; c++) s.fillRect(x + c * 6, y - c * 4, 4, 5 + c * 4, c < cubuk ? C_YESIL : C_CIZGI);
}

static void guncelleCiz()
{
  LGFX_Sprite &s = sKanal;
  const GunBilgi b = gunBilgi();
  const bool mesgulum = gunMesgul();
  const char *engel = b.durum == GUN_INDIRIYOR || b.durum == GUN_BITTI ? NULL : acikKanal();
  char t[96];
  sayfaBasi(s, "GUNCELLE", C_YESIL);
  s.setFont(&fonts::Font0);
  s.setTextDatum(textdatum_t::middle_right);
  s.setTextColor(C_SOLUK);
  snprintf(t, sizeof t, "KARTTAKI SURUM %d", SURUM);
  s.drawString(t, 312, 26);

  // Ag satiri: solda ag adi, sagda baglanti durumu. Dokununca ag listesi acilir.
  dugme(s, K_GN_AG, 0, 0, C_KART, b.bagli ? C_YESIL : C_CIZGI);
  s.setTextDatum(textdatum_t::middle_left);
  s.setFont(&fonts::Font2);
  s.setTextColor(mesgulum && !b.bagli ? C_SOLUK : C_YAZI);
  const char *agYazi = b.ag[0] ? b.ag : "WI-FI AGI SEC";
  if (s.textWidth(agYazi) > 170) s.setFont(&fonts::Font0);               // uzun ag adi durum yazisina binmesin
  s.drawString(agYazi, K_GN_AG.x + 12, K_GN_AG.y + 18);
  const int sag = K_GN_AG.x + K_GN_AG.w;
  s.setFont(&fonts::Font0);
  s.setTextDatum(textdatum_t::middle_right);
  s.setTextColor(b.bagli ? C_YESIL : b.durum == GUN_BAGLANIYOR ? C_SARI : C_SOLUK);
  s.drawString(b.bagli ? "WI-FI BAGLI" : b.durum == GUN_BAGLANIYOR ? "BAGLANIYOR" : "BAGLI DEGIL", b.bagli ? sag - 40 : sag - 12, K_GN_AG.y + 18);
  if (b.bagli) sinyalCiz(s, sag - 32, K_GN_AG.y + 22, b.guc);

  const char *buyuk = "", *kucuk = "";
  uint16_t renk = C_YAZI;
  char ek[64] = "";
  switch (b.durum) {
    case GUN_BOS:        buyuk = "Yeni surum var mi?"; kucuk = "KONTROL ET'e bas, kayitli aga baglanip bakar"; break;
    case GUN_TARIYOR:    buyuk = "Wi-Fi araniyor..."; break;
    case GUN_BAGLANIYOR: buyuk = "Baglaniyor..."; kucuk = b.ag; break;
    case GUN_SORUYOR:    buyuk = "Surume bakiliyor..."; break;
    case GUN_GUNCEL:     buyuk = "En yeni surum yuklu"; kucuk = "Bu sayfadan cikinca Wi-Fi kapanir"; renk = C_YESIL; break;
    case GUN_YENI_VAR:   snprintf(ek, sizeof ek, "Yeni surum: %d", b.yeniSurum); buyuk = ek; kucuk = b.aciklama; renk = C_SARI; break;
    case GUN_INDIRIYOR:  snprintf(ek, sizeof ek, "Yukleniyor  %%%d", b.yuzde); buyuk = ek; kucuk = "ELEKTRIGI KESME"; break;
    case GUN_BITTI:      buyuk = "Tamam!"; kucuk = "Kart yeniden basliyor"; renk = C_YESIL; break;
    case GUN_AG_SEC:     buyuk = "Kayitli ag bulunamadi"; kucuk = "Yukaridan Wi-Fi agini sec"; renk = C_SARI; break;
    case GUN_HATA:       buyuk = b.mesaj; kucuk = "Calisan yazilim degismedi, tekrar deneyebilirsin"; renk = C_KIRMIZI; break;
  }
  if (b.durum == GUN_BOS && gunGeriDonulenSurum) {
    snprintf(ek, sizeof ek, "Surum %d acilamadi", gunGeriDonulenSurum);
    buyuk = ek; kucuk = "Kart eski surume geri dondu"; renk = C_SARI;
  }
  if (engel) { buyuk = engel; kucuk = "Guncellerken isitma kapali olmali"; renk = C_SARI; }
  s.setTextDatum(textdatum_t::middle_center);
  s.setFont(&fonts::FreeSansBold9pt7b);
  if (s.textWidth(buyuk) > 306) s.setFont(&fonts::Font2);
  s.setTextColor(renk);
  s.drawString(buyuk, 160, 118);
  s.setFont(&fonts::Font2);
  if (s.textWidth(kucuk) > 310) s.setFont(&fonts::Font0);
  s.setTextColor(C_SOLUK);
  s.drawString(kucuk, 160, 142);
  if (b.durum == GUN_INDIRIYOR) {
    s.fillRoundRect(30, 162, 260, 14, 7, C_CIZGI);
    if (b.yuzde > 4) s.fillRoundRect(30, 162, 260 * b.yuzde / 100, 14, 7, C_YESIL);
  }

  if (b.durum == GUN_INDIRIYOR || b.durum == GUN_BITTI) {}               // dugme yok
  else if (mesgulum || engel) buyukDugme(s, K_GN_BAS, mesgulum ? "BEKLE..." : "KONTROL ET", C_PASIF, false);
  else if (b.durum == GUN_YENI_VAR) buyukDugme(s, K_GN_BAS, "YUKLE", C_YESIL, true);
  else buyukDugme(s, K_GN_BAS, "KONTROL ET", C_MAVI, true);
  sayfaBas(s);
}

static void wifiCiz()
{
  LGFX_Sprite &s = sKanal;
  const int n = gunAgSayisi();
  sayfaBasi(s, "WI-FI AGI SEC", C_YESIL);
  if (gunMesgul() || !n) {
    s.setFont(&fonts::FreeSansBold9pt7b);
    s.setTextDatum(textdatum_t::middle_center);
    s.setTextColor(C_SOLUK);
    s.drawString(gunMesgul() ? "Araniyor..." : "Ag bulunamadi", 160, 118);
  }
  for (int i = 0; i < WF_SATIR && !gunMesgul(); i++) {
    if (wfBas + i >= n) break;
    const GunAg a = gunAgOku(wfBas + i);
    const Kutu k = { 10, 54 + i * 37, 300, 34 };
    dugme(s, k, 0, 0, C_KART, a.kayitli ? C_YESIL : C_CIZGI);
    s.setFont(&fonts::Font2);
    s.setTextDatum(textdatum_t::middle_left);
    s.setTextColor(C_YAZI);
    s.drawString(a.ad, k.x + 12, k.y + 17);
    s.setFont(&fonts::Font0);
    s.setTextDatum(textdatum_t::middle_right);
    s.setTextColor(a.kayitli ? C_YESIL : C_SOLUK);
    if (a.kayitli || !a.sifreli) s.drawString(a.kayitli ? "KAYITLI" : "SIFRESIZ", k.x + 262, k.y + 17);
    sinyalCiz(s, k.x + 270, k.y + 21, a.guc);
  }
  ayarDugmesi(s, K_WF_YENI, "YENILE", C_CIZGI, gunMesgul() ? C_PASIF : C_YAZI);
  ayarDugmesi(s, K_WF_DIGER, "DIGERLERI", C_CIZGI, n > WF_SATIR && !gunMesgul() ? C_YAZI : C_PASIF);
  sayfaBas(s);
}

// ---- Klavye: 4 satir 10 tus (32 x 36), altta islev tuslari ----
static const char *KLV_HARF[4]  = { "1234567890", "qwertyuiop", "asdfghjkl@", "zxcvbnm._-" };
static const char *KLV_SIMGE[4] = { "1234567890", "!@#$%^&*()", "-_=+[]{}\\|", "/?.,;:'\"<>" };
#define KLV_Y      50
#define KLV_SAT    38
#define KLV_ALT_Y 204
static const Kutu K_KLV[5] = { {2, KLV_ALT_Y, 54, 34}, {58, KLV_ALT_Y, 54, 34}, {114, KLV_ALT_Y, 76, 34}, {192, KLV_ALT_Y, 54, 34}, {248, KLV_ALT_Y, 70, 34} };
enum { KLV_BUYUK = 40, KLV_SIMGELER, KLV_BOSLUK, KLV_SIL, KLV_TAMAM };

static char klvHarf(int no)
{
  char c = (klvSimge ? KLV_SIMGE : KLV_HARF)[no / 10][no % 10];
  return (klvBuyuk && !klvSimge && c >= 'a' && c <= 'z') ? c - 32 : c;
}

static bool klvTamamOlur() { return strlen(klvYazi) >= 8; }              // WPA sifresi en az 8 harf

static void klavyeCiz()
{
  LGFX_Sprite &s = sKanal;
  const int parlak = millis() - klvTusZaman < 200 ? klvTus : -1;
  s.fillScreen(C_ARKA);
  geriOku(s);
  s.setFont(&fonts::Font0);
  s.setTextDatum(textdatum_t::middle_left);
  s.setTextColor(C_SOLUK);
  char t[56];
  snprintf(t, sizeof t, "%s SIFRESI", klvAd);
  s.drawString(t, 80, 8);
  s.fillRoundRect(76, 16, 240, 28, 6, C_KART);
  s.drawRoundRect(76, 16, 240, 28, 6, C_YESIL);
  s.setFont(&fonts::Font2);
  s.setTextColor(C_YAZI);
  const char *y = klvYazi;
  while (s.textWidth(y) > 222) y++;                                      // uzun sifrenin sonu gorunur
  s.drawString(y, 82, 30);
  if (millis() / 500 % 2) s.fillRect(83 + s.textWidth(y), 21, 2, 18, C_YESIL);

  s.setTextDatum(textdatum_t::middle_center);
  for (int i = 0; i < 40; i++) {
    const int x = i % 10 * 32, ty = KLV_Y + i / 10 * KLV_SAT;
    const char h[2] = { klvHarf(i), 0 };
    s.fillRoundRect(x + 1, ty, 30, KLV_SAT - 3, 5, i == parlak ? C_YESIL : C_KART);
    s.setFont(&fonts::FreeSansBold9pt7b);
    s.setTextColor(i == parlak ? C_ARKA : i < 10 && !klvSimge ? C_SOLUK : C_YAZI);
    s.drawString(h, x + 16, ty + 17);
  }
  const char *AD[5] = { "BUYUK", klvSimge ? "abc" : "#+=", "BOSLUK", "SIL", "BAGLAN" };
  for (int i = 0; i < 5; i++) {
    const bool secili_ = (i == 0 && klvBuyuk) || (i == 1 && klvSimge) || parlak == KLV_BUYUK + i;
    const bool pasif = (i == 4 && !klvTamamOlur()) || (i == 0 && klvSimge);
    const uint16_t r = pasif ? C_PASIF : i == 4 ? C_YESIL : C_YAZI;
    dugme(s, K_KLV[i], 0, 0, secili_ ? karistir(C_ARKA, C_YESIL, 90) : C_KART, i == 4 ? r : secili_ ? C_YESIL : C_CIZGI);
    s.setFont(&fonts::Font0);
    s.setTextColor(r);
    s.drawString(AD[i], K_KLV[i].x + K_KLV[i].w / 2, K_KLV[i].y + 17);
  }
  sayfaBas(s);
}

// Acik sayfayi cizer
static void sayfaCiz()
{
  if (sayfa != S_ANA) isBasla(IS_SAYFA);     // sayfaBas ya da en alttaki isBitir bitirir
  switch (sayfa) {
    case S_ANA:       anaCiz();      break;
    case S_KANAL:     kanalCiz();    break;
    case S_AYAR:      ayarCiz();     break;
    case S_GUC:       gucCiz();      break;
    case S_GUNCELLE:  guncelleCiz(); break;
    case S_WIFI:      wifiCiz();     break;
    case S_KLAVYE:    klavyeCiz();   break;
    case S_KAL_SEC:   kalSecCiz();   break;
    case S_KAL_NOKTA: kalNoktaCiz(); break;
    case S_KAL_OLC:   kalOlcCiz();   break;
    case S_OTO:       otoCiz();      break;
  }
  isBitir();
}

static void sayfaAc(Sayfa y)
{
  sayfa = y;
  birakBekle = true;
  bipIste(1);
  if (y == S_ANA) gfx.fillScreen(C_ARKA);
  sayfaCiz();
}

// =====================================================================
//  Dokunmatik
// =====================================================================
static void dokunmatikKalibre(bool zorla)
{
  uint16_t cal[8];
  ekranAyar.begin("donanim", false);          // donanim testinde kaydedilen ayar
  bool kayitli = ekranAyar.getBytesLength("cal") == sizeof(cal);
  if (!zorla && kayitli) {
    ekranAyar.getBytes("cal", cal, sizeof(cal));
    gfx.setTouchCalibrate(cal);
    ekranAyar.end();
    return;
  }
  gfx.fillScreen(TFT_BLACK);
  gfx.setFont(&fonts::Font2);
  gfx.setTextColor(TFT_WHITE, TFT_BLACK);
  gfx.setTextDatum(textdatum_t::middle_center);
  gfx.drawString("DOKUNMATIK AYARI", 160, 100);
  gfx.drawString("Kosedeki oklarin ucuna sirayla dokun", 160, 124);
  gfx.calibrateTouch(cal, TFT_YELLOW, TFT_BLACK, 20);
  gfx.setTouchCalibrate(cal);
  ekranAyar.putBytes("cal", cal, sizeof(cal));
  ekranAyar.end();
}

static bool dokunmaOku(int32_t &x, int32_t &y)
{
  isBasla(IS_DOKUNMA);
  const bool dokunuyor = gfx.getTouch(&x, &y);
  isBitir();
  if (!dokunuyor) return false;
  if (DOKUNMA_X_TERS) x = gfx.width()  - 1 - x;
  if (DOKUNMA_Y_TERS) y = gfx.height() - 1 - y;
  return true;
}

static bool oncekiBasili = false;
static uint32_t basmaZaman = 0, sonTekrar = 0, sonBirakma = 0;

static uint32_t sonAyarDegisim = 0;    // 0: kaydedilecek degisiklik yok

static void hedefDegistir(int fark)
{
  sonAyarDegisim = max((uint32_t)millis(), (uint32_t)1);
  int mn = (secili < 2) ? HAVYA_MIN : SH_MIN;
  int mx = (secili < 2) ? HAVYA_MAX : shHedefSiniri(shFan);
  hedef[secili] = constrain(gosterHedef(secili) + fark, mn, mx);
  KanalGor g = kanalOku(secili);
  if (secili < 2) havyaAyarla(secili + 1, g.acik, hedef[secili]);
  else            shAyarla(g.acik, hedef[secili]);
}

static void fanDegistir(int fark)
{
  sonAyarDegisim = max((uint32_t)millis(), (uint32_t)1);
  shFan = constrain(shFan + fark, SH_FAN_MIN, SH_FAN_MAX);
  shFanAyarla(shFan);
}

static void basDur(int k)
{
  KanalGor g = kanalOku(k);
  if (baslatKilitli(g)) return;             // uc yok: baslatma tusu calismaz
  bool ac = !g.acik;
  if (k < 2) { havyaAyarla(k + 1, ac, hedef[k]); hedefleriKaydet(); }  // calisma durumu hemen kaydedilir
  else       shAyarla(ac, hedef[k]);
  bipIste(1);
}

static void anaDokunma(int x, int y)
{
  for (int k = 0; k < 3; k++) {
    if (y < K_KART[k].y || x < K_KART[k].x || x >= K_KART[k].x + K_KART[k].w) continue;
    if (y >= GUC_Y) { basDur(k); return; }
    secili = k; sayfaAc(S_KANAL);
    return;
  }
  if (y < K_KART[0].y && x >= K_AYAR.x - 2) { sayfaAc(S_AYAR); return; }
  if (y < K_KART[0].y && x >= K_EMME.x - 4) {
    EmmeMod m = emmeModu();
    emmeAyarla(m == EMME_OTO ? EMME_ACIK : (m == EMME_ACIK ? EMME_KAPALI : EMME_OTO));
    sonAyarDegisim = max((uint32_t)millis(), (uint32_t)1);
    bipIste(1);
    return;
  }
  if (y < K_KART[0].y && x >= K_UYKU.x - 4) {              // ay dugmesi: ekrani karart
    if (calisanVar()) bipIste(2);                          // havya / sicak hava calisirken ya da hatada olmaz
    else ekraniKarart();
  }
}

// Dokunma alanlari cizilen dugmelerden biraz buyuk: kenara basinca da algilasin
static void kanalDokunma(int x, int y, bool yeni, bool hizli)
{
  if (y < 51) {
    if (yeni && x < 78) sayfaAc(S_ANA);
    return;
  }
  if (y >= 185) { if (yeni && x >= 60 && x < 260) basDur(secili); return; }
  int yon = (x < 112) ? -1 : (x >= 208 ? 1 : 0);
  if (yon == 0) return;
  if (secili == 2 && y >= 117) fanDegistir(yon * SH_FAN_ADIM);
  else                         hedefDegistir(yon * HEDEF_ADIM * (hizli ? 2 : 1));
  if (yeni) bipIste(1);
}

static bool geriMi(int x, int y) { return y < 52 && x < 80; }

// ---- kalibrasyon akisi ----
static bool otoBekliyor = false;           // OTO PID bitince kaydedilecek
static void otoHazirla() { otoPidSifirla(); otoBekliyor = false; sayfaAc(S_OTO); }

static void kalIsitmayiKes()
{
  if (kalKanal < 2) havyaAyarla(kalKanal + 1, false, hedef[kalKanal]);   // kullanicinin hedefi geri gelir
  else            { shAyarla(false, hedef[2]); shKalibrasyonModu(false); }
}

static void kalOlcumeBasla(int nokta)
{
  if (kalKanal < 2 && havyaBilgi(kalKanal + 1).durum == HV_UC_YOK) {
    kalMesajYaz("Uc takili degil", false); bipIste(2); kalNoktaCiz(); return;
  }
  kalNokta = nokta;
  kalDeger = KAL_NOKTA[nokta];
  kalDegerGirildi = false;
  kalHazir = false;
  kalBas = millis(); kalSabitBas = 0; kalDuzBas = millis(); kalDuzHam = -100;
  kalMesaj[0] = 0;
  if (kalKanal < 2) havyaAyarla(kalKanal + 1, true, KAL_NOKTA[nokta]);
  else            { shKalibrasyonModu(true); shAyarla(true, KAL_NOKTA[nokta]); }
  sayfaAc(S_KAL_OLC);
}

// Olcum sayfasi acikken surekli: sicaklik oturdu mu, sure doldu mu
static void kalIzle()
{
  uint32_t t = millis();
  if (t - kalBas > KAL_SURE_MS) {
    kalIsitmayiKes();
    kalMesajYaz("Sure doldu, isitma kapatildi", false);
    sayfaAc(S_KAL_NOKTA);
    return;
  }
  float sic, ham; bool calisiyor, dayandi = false;
  if (kalKanal < 2) {
    HavyaBilgi b = havyaBilgi(kalKanal + 1);
    if (b.durum == HV_UC_YOK && !b.calisiyor) {      // uc cekildi, kanal kapandi
      kalIsitmayiKes();
      kalMesajYaz("Uc cikti, noktaya tekrar dokun", false);
      sayfaAc(S_KAL_NOKTA);
      return;
    }
    sic = b.sicaklik; ham = b.ham; calisiyor = (b.durum == HV_HAZIR || b.durum == HV_ISINIYOR);
  } else {
    ShBilgi b = shBilgi();
    sic = b.sicaklik; ham = b.ham; calisiyor = (b.durum == SH_HAZIR || b.durum == SH_ISINIYOR);
    dayandi = b.sinirda || b.yuzde >= 80;            // hedefe cikamiyor ama sabitlendiyse yine olculebilir
  }
  uint32_t bekle = kalKanal < 2 ? KAL_OTURMA_HAVYA_MS : KAL_OTURMA_SH_MS;
  if (fabsf(ham - kalDuzHam) > 4) { kalDuzHam = ham; kalDuzBas = t; }
  float uzak = fabsf(sic - KAL_NOKTA[kalNokta]);
  bool yerinde = calisiyor && (uzak <= (kalHazir ? 12 : 6) || (dayandi && uzak <= 90 && t - kalDuzBas > bekle));
  if (!yerinde) { kalSabitBas = 0; kalHazir = false; }
  else {
    if (!kalSabitBas) kalSabitBas = t ? t : 1;
    if (!kalHazir && t - kalSabitBas >= bekle) { kalHazir = true; bipIste(2); }
  }
  if (!kalDegerGirildi && sic > 50) kalDeger = roundf(sic);
}

static void kalKaydetBasildi()
{
  if (!kalHazir) return;
  KalSonuc r = kalKaydet(kalKanal + 1, kalNokta, kalDeger);
  if (r == KAL_TAMAM) {
    kalIsitmayiKes();
    kalMesajYaz("Kaydedildi", true);
    sayfaAc(S_KAL_NOKTA);
    return;
  }
  if (r == KAL_TUTARSIZ && kalKanal == 2 && fabsf(shBilgi().sicaklik - KAL_NOKTA[kalNokta]) > 12) {
    // kol bu noktaya cikamadi, vardigi yer de bir onceki noktayla neredeyse ayni
    kalIsitmayiKes();
    kalMesajYaz("Kol buraya cikamiyor, bu noktayi atla", false);
    sayfaAc(S_KAL_NOKTA);
    return;
  }
  kalMesajYaz(r == KAL_FARK_BUYUK ? "FARK COK BUYUK" : (r == KAL_TUTARSIZ ? "DIGERIYLE UYUMSUZ" : "HENUZ OTURMADI"), false);
  bipIste(3);
}

// ---------- Guc siniri sayfasi ----------
static void gucDokunma(int x, int y)
{
  if (geriMi(x, y)) { sayfaAc(S_AYAR); return; }            // kaydetmeden cikar
  if (y >= 185) {
    if (x < 60 || x >= 260 || gucSecim == gucSiniri()) return;
    const uint32_t t = millis();
    if (gucSecim > GUC_UYARI) {                             // yuksek guc: bir daha sor
      const uint32_t gecen = t - gucOnay;
      if (!gucOnay || gecen > GUC_ONAY_MS) { gucOnay = t ? t : 1; bipIste(3); return; }
      if (gecen < 600) return;                              // yanlislikla cift dokunma onay sayilmasin
    }
    gucSiniriAyarla(gucSecim);
    gucOnay = 0;
    snprintf(ayarMesaj, sizeof(ayarMesaj), "Guc %%%d kaydedildi", gucSecim);
    ayarMesajZaman = millis();
    sayfaAc(S_AYAR);
    return;
  }
  if (y < 52) return;
  const int yon = (x < 112) ? -1 : (x >= 208 ? 1 : 0);
  const int eski = gucSecim;
  gucSecim = constrain(gucSecim + yon * GUC_ADIM, GUC_EN_AZ, GUC_EN_COK);
  if (gucSecim == eski) return;
  gucOnay = 0;
  bipIste(eski <= GUC_UYARI && gucSecim > GUC_UYARI ? 3 : 1);   // uyari sinirini gecerken uc bip
}

// ---------- Internetten guncelleme ----------
static void guncelleDokunma(int x, int y)
{
  const GunBilgi b = gunBilgi();
  if (gunMesgul() || b.durum == GUN_BITTI) {                 // is surerken cikilmaz
    bipIste(2);
    return;
  }
  if (geriMi(x, y)) { sayfaAc(S_AYAR); return; }             // Wi-Fi'yi loop() kapatir
  if (icinde(K_GN_AG, x, y)) { wfBas = 0; gunTara(); sayfaAc(S_WIFI); return; }
  if (y < 185 || x < 50 || x >= 270) return;
  if (acikKanal()) { bipIste(2); return; }
  gunGeriDonulenSurum = 0;
  if (b.durum == GUN_YENI_VAR) gunIndir(); else gunKontrol();
  bipIste(1);
}

static void wifiDokunma(int x, int y)
{
  if (geriMi(x, y)) { if (gunMesgul()) bipIste(2); else sayfaAc(S_GUNCELLE); return; }
  if (gunMesgul()) return;
  if (y >= 202) {
    if (x < 160) { wfBas = 0; gunTara(); bipIste(1); }
    else if (gunAgSayisi() > WF_SATIR) { wfBas = wfBas + WF_SATIR < gunAgSayisi() ? wfBas + WF_SATIR : 0; bipIste(1); }
    return;
  }
  if (y < 54) return;
  const int i = wfBas + (y - 54) / 37;
  if (i >= gunAgSayisi() || (y - 54) / 37 >= WF_SATIR) return;
  const GunAg a = gunAgOku(i);
  if (a.kayitli)       { gunAgSec(a.ad);      sayfaAc(S_GUNCELLE); }
  else if (!a.sifreli) { gunAgDene(a.ad, ""); sayfaAc(S_GUNCELLE); }
  else {
    if (strcmp(klvAd, a.ad) != 0) klvYazi[0] = 0;            // ayni agda yanlis sifre duzeltilebilsin
    strlcpy(klvAd, a.ad, sizeof klvAd);
    klvBuyuk = klvSimge = false;
    klvTus = -1;
    sayfaAc(S_KLAVYE);
  }
}

static void klavyeDokunma(int x, int y, bool yeni)
{
  if (y < 46) { if (yeni && x < 76) sayfaAc(S_WIFI); return; }
  int no;
  if (y >= KLV_ALT_Y - 2) { no = 4; for (int i = 3; i >= 0; i--) if (x < K_KLV[i + 1].x - 1) no = i; no += KLV_BUYUK; }
  else no = constrain((y - KLV_Y + 1) / KLV_SAT, 0, 3) * 10 + constrain(x / 32, 0, 9);
  if (!yeni && no != KLV_SIL) return;                        // basili tutunca sadece silme tekrarlar
  const int n = strlen(klvYazi);
  klvTus = no;
  klvTusZaman = millis();
  if (no < 40 || no == KLV_BOSLUK) {
    if (n >= (int)sizeof klvYazi - 1) { bipIste(2); return; }
    klvYazi[n] = no == KLV_BOSLUK ? ' ' : klvHarf(no);
    klvYazi[n + 1] = 0;
    if (!klvSimge) klvBuyuk = false;                         // buyuk harf tek harflik
  }
  else if (no == KLV_SIL)      { if (n) klvYazi[n - 1] = 0; }
  else if (no == KLV_BUYUK)    { if (!klvSimge) klvBuyuk = !klvBuyuk; }
  else if (no == KLV_SIMGELER) { klvSimge = !klvSimge; klvBuyuk = false; }
  else if (no == KLV_TAMAM) {
    if (!klvTamamOlur()) { bipIste(2); return; }
    gunAgDene(klvAd, klvYazi);
    sayfaAc(S_GUNCELLE);
    return;
  }
  if (yeni) bipIste(1);
}

static void ayarDokunma(int x, int y)
{
  if (geriMi(x, y)) { sayfaAc(S_ANA); return; }
  if (icinde(K_A_KALIB, x, y)) { kalMesaj[0] = 0; sayfaAc(S_KAL_SEC); return; }
  if (icinde(K_A_GUNC, x, y)) { gunAcik = true; gunGeriDonulenSurum = gunGeriDonulen(); if (!acikKanal() && !gunGeriDonulenSurum && gunKayitliAgVar()) gunKontrol(); sayfaAc(S_GUNCELLE); return; }
  if (icinde(K_A_GUC, x, y)) { gucSecim = gucSiniri(); gucOnay = 0; sayfaAc(S_GUC); return; }
  if (icinde(K_A_RITIM, x, y)) {
    ritimModuAyarla(!ritimModuAcik());
    snprintf(ayarMesaj, sizeof(ayarMesaj), "Kaydedildi");
  } else if (icinde(K_A_SIFIRLA, x, y)) {
    hatalariSifirla();
    snprintf(ayarMesaj, sizeof(ayarMesaj), "Hatalar sifirlandi");
  } else if (icinde(K_A_DOKUNMA, x, y)) {
    dokunmatikKalibre(true);
    snprintf(ayarMesaj, sizeof(ayarMesaj), "Dokunmatik ayarlandi");
  } else if (icinde(K_A_KAYDET, x, y)) {
    ayarlariKaydet();
    snprintf(ayarMesaj, sizeof(ayarMesaj), "Kaydedildi");
  } else return;
  bipIste(1);
  ayarMesajZaman = millis();
}

static void kalDokunma(int x, int y, bool yeni, bool hizli)
{
  if (sayfa == S_KAL_SEC) {
    if (!yeni) return;
    if (geriMi(x, y)) { sayfaAc(S_AYAR); return; }
    for (int k = 0; k < 3; k++) if (icinde(K_KS[k], x, y)) { kalKanal = k; kalFabZaman = 0; kalMesaj[0] = 0; sayfaAc(S_KAL_NOKTA); return; }
  } else if (sayfa == S_KAL_NOKTA) {
    if (!yeni) return;
    if (geriMi(x, y)) { sayfaAc(S_KAL_SEC); return; }
    for (int i = 0; i < KAL_NOKTA_SAYISI; i++) if (icinde(K_KN[i], x, y)) { kalOlcumeBasla(i); return; }
    if (y >= K_KN_FAB.y && y < K_KN_FAB.y + K_KN_FAB.h) {
      if (kalKanal == 2 && x < 160) { otoHazirla(); return; }
      if (kalFabZaman && millis() - kalFabZaman < 3000) {
        kalSifirla(kalKanal + 1);
        kalFabZaman = 0;
        kalMesajYaz(kalKanal == 2 ? "Kalibrasyon ve PID silindi" : "Kalibrasyon silindi", true);
        bipIste(2);
      } else { kalFabZaman = max((uint32_t)millis(), (uint32_t)1); bipIste(1); }
    }
  } else if (sayfa == S_KAL_OLC) {
    if (y < 52) { if (yeni && x < 80) { kalIsitmayiKes(); sayfaAc(S_KAL_NOKTA); } return; }
    if (y >= 185) { if (yeni && x >= 60 && x < 260) kalKaydetBasildi(); return; }
    if (!kalHazir) return;
    int yon = (x < 112) ? -1 : (x >= 208 ? 1 : 0);
    if (yon == 0) return;
    kalDegerGirildi = true;
    kalDeger = constrain(kalDeger + yon * (hizli ? 5 : 1), 50.0f, 600.0f);
    if (yeni) bipIste(1);
  } else if (sayfa == S_OTO) {
    if (!yeni) return;
    OtoBilgi o = otoPidBilgi();
    bool calisiyor = (o.durum == OTO_ISINIYOR || o.durum == OTO_OLCUYOR);
    if (geriMi(x, y)) { if (calisiyor) otoPidDurdur(); shAyarla(false, hedef[2]); sayfaAc(S_KAL_NOKTA); return; }
    if (y >= 185 && x >= 60 && x < 260) {
      if (calisiyor) otoPidDurdur(); else { shAyarla(false, hedef[2]); otoPidBaslat(); otoBekliyor = true; }
      bipIste(1);
    }
  }
}

// =====================================================================
//  Ekran koruyucu (SD karttaki yunus videosu)
// =====================================================================
static bool koruyucu = false;
static bool karanlik = false;              // video da durdu, ekran isigi sonuk
static uint32_t koruyucuBaslangic = 0;
static uint32_t sonHareket = 0;            // son dokunma, stand degisimi ya da calisma
static uint32_t koruyucuKareZaman = 0, koruyucuBakis = 0, koruyucuBirakma = 0;
static int koruyucuKare = 0, koruyucuStand = 0, koruyucuFark = 0;

// Hangi cihazlar standda (bit 0-1 havyalar, bit 2 sicak hava)
static int standDurumu()
{
  return (havyaBilgi(1).standda ? 1 : 0) | (havyaBilgi(2).standda ? 2 : 0) | (shBilgi().standda ? 4 : 0);
}

// Bir kanal gercekten calisiyor (standda degil), test ediliyor ya da hatada
static bool calisanVar()
{
  for (int n = 1; n <= 2; n++) {
    HavyaDurum d = havyaBilgi(n).durum;
    if (d == HV_ISINIYOR || d == HV_HAZIR || d == HV_HATA || d == HV_TEST) return true;
  }
  ShDurum d = shBilgi().durum;
  return d == SH_FAN_BASLIYOR || d == SH_ISINIYOR || d == SH_HAZIR || d == SH_HATA || d == SH_TEST;
}

// Koruyucu simdi baslamasin
static bool mesgul() { return calisanVar() || shBilgi().durum == SH_SOGUYOR || sayfa == S_KAL_OLC || otoBekliyor || gunMesgul(); }

static void koruyucuBitir(bool dokunma)
{
  koruyucu = false;
  sonHareket = millis();
  sayfa = S_ANA;
  birakBekle = true;                       // uyandiran dokunus alttaki dugmeye basmasin
  if (dokunma) bipIste(1);                 // sadece ekran uyanir; havyanin stand suresi ve kis uykusu surer
  gfx.fillScreen(C_ARKA);
  anaCiz();
  if (karanlik) { karanlik = false; digitalWrite(BACKLIGHT_PIN, HIGH); }   // once ciz, sonra isigi yak
}

static void koruyucuBasla(bool elle)
{
  static bool soylendi = false;
  sonHareket = millis();                   // baslamazsa KORUYUCU_DK sonra yeniden dener
  const char *hata = yunusYukle();         // ilk seferde kart okunur (1-2 sn), kontrol gorevi etkilenmez
  if (hata[0]) {
    if (elle || !soylendi) {               // kendiliginden denemede hatayi bir kez goster
      soylendi = true;
      gfx.fillScreen(TFT_BLACK);
      gfx.setFont(&fonts::FreeSansBold9pt7b);
      gfx.setTextDatum(textdatum_t::middle_center);
      gfx.setTextColor(C_SARI);
      gfx.drawString(hata, 160, 120);
      delay(2500);
    }
    koruyucuBitir(false);
    return;
  }
  koruyucu = true;
  koruyucuKare = 0;
  koruyucuStand = standDurumu();
  koruyucuFark = 0;
  koruyucuBaslangic = koruyucuKareZaman = koruyucuBakis = koruyucuBirakma = millis();
  gfx.fillScreen(TFT_BLACK);
}

// Ay dugmesi: video oynatmadan ekrani hemen karartir. Dokununca ya da standdan kaldirinca uyanir.
// Havyalarin stand suresi ve uykusu etkilenmez.
static void ekraniKarart()
{
  birakBekle = true;                       // basan parmak kalkmadan uyanmasin
  koruyucu = karanlik = true;
  koruyucuStand = standDurumu();
  koruyucuFark = 0;
  koruyucuBaslangic = koruyucuKareZaman = koruyucuBakis = koruyucuBirakma = millis();
  digitalWrite(BACKLIGHT_PIN, LOW);
  gfx.fillScreen(TFT_BLACK);
}

static void koruyucuAdim()
{
  const uint32_t KARE_MS = 1000 / YUNUS_FPS;
  uint32_t t = millis();
  int32_t x, y;
  if (dokunmaOku(x, y)) {
    if (!birakBekle) { oncekiBasili = true; koruyucuBitir(true); return; }
    koruyucuBirakma = t;
  } else if (t - koruyucuBirakma > 200) {
    birakBekle = false;                    // baslatan parmak kalkti
    oncekiBasili = false;
  }
  if (t - koruyucuBakis >= 100) {
    koruyucuBakis = t;
    koruyucuFark = (standDurumu() != koruyucuStand) ? koruyucuFark + 1 : 0;
    if (koruyucuFark >= 3 || calisanVar()) { koruyucuBitir(false); return; }   // standdan kaldirildi / hata
  }
  if (karanlik) { delay(20); return; }     // uyandirma kosullari yukarida bakilmaya devam eder
  if (t - koruyucuBaslangic >= KARANLIK_DK * 60000UL) {
    karanlik = true;
    digitalWrite(BACKLIGHT_PIN, LOW);
    gfx.fillScreen(TFT_BLACK);
    return;
  }
  if (t - koruyucuKareZaman >= KARE_MS) {
    koruyucuKareZaman = (t - koruyucuKareZaman > 2 * KARE_MS) ? t : koruyucuKareZaman + KARE_MS;
    uint32_t boy;
    const uint8_t *k = yunusKare(koruyucuKare, boy);
    if (k) gfx.drawJpg(k, boy, 0, 0);
    if (++koruyucuKare >= yunusKareSayisi()) koruyucuKare = 0;
  }
  delay(5);
}

// Ana dongude: hareket varsa sureyi bastan baslatir, sure dolunca koruyucuyu acar
static void koruyucuIzle()
{
  static int sonStand = -1;
  int st = standDurumu();
  if (st != sonStand || mesgul()) { sonStand = st; sonHareket = millis(); }
  if (millis() - sonHareket >= KORUYUCU_DK * 60000UL) koruyucuBasla(false);
}

static void dokunmaKontrol()
{
  int32_t x, y;
  bool basili = dokunmaOku(x, y);
  uint32_t t = millis();
  bool yeni = basili && !oncekiBasili && t - sonBirakma > 80;
  bool tekrar = false;
  if (yeni) { basmaZaman = t; sonTekrar = t; }
  if (basili && oncekiBasili && t - basmaZaman > TUS_TEKRAR_BAS && t - sonTekrar > TUS_TEKRAR_ARA) {
    tekrar = true;
    sonTekrar = t;
  }
  if (!basili && oncekiBasili) sonBirakma = t;
  oncekiBasili = basili;
  if (!basili) { birakBekle = false; return; }
  sonHareket = t;
  if (birakBekle || (!yeni && !tekrar)) return;

  // Ana ekranda baslik yazisina basili tutmak: ekran koruyucu hemen baslar
  if (sayfa == S_ANA && tekrar && t - basmaZaman > 1000 && x < K_UYKU.x - 4 && y < K_KART[0].y) {
    birakBekle = true;
    if (mesgul()) bipIste(2); else koruyucuBasla(true);
    return;
  }

  bool hizli = tekrar && t - basmaZaman > TUS_HIZLI_BAS;
  Sayfa onceki = sayfa;
  if (sayfa == S_ANA)        { if (yeni) anaDokunma(x, y); }
  else if (sayfa == S_KANAL) kanalDokunma(x, y, yeni, hizli);
  else if (sayfa == S_AYAR)  { if (yeni) ayarDokunma(x, y); }
  else if (sayfa == S_GUC)   { if (yeni) gucDokunma(x, y); }
  else if (sayfa == S_GUNCELLE) { if (yeni) guncelleDokunma(x, y); }
  else if (sayfa == S_WIFI)     { if (yeni) wifiDokunma(x, y); }
  else if (sayfa == S_KLAVYE)   klavyeDokunma(x, y, yeni);
  else                       kalDokunma(x, y, yeni, hizli);
  if (sayfa == onceki) sayfaCiz();     // sayfa degistiyse zaten cizildi
}

// =====================================================================
void setup()
{
  // EN ONCE: isiticilar kapali (kontrolBaslat da ayni seyi yapar ama ekran acilana kadar beklemesin)
  digitalWrite(PIN_HAVYA1, HIGH);   pinMode(PIN_HAVYA1, OUTPUT);
  digitalWrite(PIN_HAVYA2, HIGH);   pinMode(PIN_HAVYA2, OUTPUT);
  digitalWrite(PIN_SSR, LOW);       pinMode(PIN_SSR, OUTPUT);
  digitalWrite(PIN_EMME_ROLE, LOW); pinMode(PIN_EMME_ROLE, OUTPUT);

  Serial.begin(115200);
  Serial.printf("Havya istasyonu, derleme %s %s, guc siniri varsayilan %%%d\n", __DATE__, __TIME__, GUC_VARSAYILAN);

  gfx.init();                       // dokunmatigin I2C hattini da acar (ADS1115 ayni hatta)
  gfx.setRotation(EKRAN_TERS ? 2 : 0);
  pinMode(BACKLIGHT_PIN, OUTPUT);
  digitalWrite(BACKLIGHT_PIN, HIGH);
  gfx.fillScreen(C_ARKA);

  dokunmatikKalibre(false);

  for (int k = 0; k < 3; k++) {
    sKart[k].setColorDepth(16);
    sKart[k].setPsram(true);
    sKart[k].createSprite(K_KART[k].w, K_KART[k].h);
  }
  sBaslik.setColorDepth(16); sBaslik.setPsram(true); sBaslik.createSprite(K_BASLIK.w, K_BASLIK.h);
  sKanal.setColorDepth(16);  sKanal.setPsram(true);  sKanal.createSprite(320, 240);

  kontrolBaslat();                  // I2C acildiktan SONRA

  // Son kaydedilen sicakliklarla basla (isiticilar KAPALI baslar, BASLAT'a basmak gerekir)
  hedefleriOku(hedef[0], hedef[1], hedef[2]);
  shFan = shFanOku();
  // Enerji gelince havyalar son ayarlanan sicaklikla calisir:
  //   standdaysa en fazla uyku sicakligina (HAVYA_UYKU) isinir, kaldirinca hedefe cikar;
  //   standda DEGILSE KAPALI kalir, ekrandan BASLAT'a basilana kadar isitmaz.
  //   Uc takili olmayan havyanin kanali KAPALI kalir, "UC YOK" gosterir.
  // Sicak hava ASLA kendiliginden baslamaz; sadece sicaklik ayari korunur.
  for (int n = 1; n <= 2; n++) {
#if HAVYA_ACILISTA_DEVAM == 2
    havyaAyarla(n, true, hedef[n - 1]);
    havyaAcilisUykusu(n);            // standdan kaldirilana (ya da +/-'ye basilana) kadar en fazla uyku sicakligi
#elif HAVYA_ACILISTA_DEVAM == 1
    if (havyaAcilistaAcikti(n)) havyaAyarla(n, true, hedef[n - 1]);
#endif
  }

  gfx.fillScreen(C_ARKA);
  anaCiz();
  sonHareket = millis();
}

void loop()
{
  static uint32_t sonCizim = 0;
  static bool saglam = false;
  if (!saglam && millis() >= GUN_SAGLAM_MS) { saglam = true; gunAcilisTamam(); }
  if (gunAcik && (koruyucu || !gunSayfasi()) && !gunMesgul()) { gunKapat(); gunAcik = false; memset(klvYazi, 0, sizeof klvYazi); }
  if (koruyucu) { koruyucuAdim(); return; }
  dokunmaKontrol();
  if (koruyucu) return;
  // Ayar degistikten 3 sn sonra (dokunma bitince) otomatik kaydet
  if (sonAyarDegisim && millis() - sonAyarDegisim >= OTOKAYIT_MS) {
    sonAyarDegisim = 0;
    hedefleriKaydet();
  }
  if (millis() - sonCizim >= EKRAN_YENILE_MS) {
    sonCizim = millis();
    if (sayfa == S_KAL_OLC) kalIzle();
    if (otoBekliyor) {                 // OTO PID bitti mi
      OtoBilgi o = otoPidBilgi();
      if (o.durum == OTO_BITTI) { pidKaydet(); otoBekliyor = false; }
      else if (o.durum == OTO_IPTAL) otoBekliyor = false;
    }
    koruyucuIzle();
    if (koruyucu) return;
    sayfaCiz();
  }
  delay(10);
}
