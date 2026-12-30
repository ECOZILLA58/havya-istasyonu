// =====================================================================
//  Kontrol cekirdegi
//  Ayri bir FreeRTOS gorevinde (core 0) calisir. Ekran donsa bile
//  isitma, fan ve guvenlik kontrolleri devam eder.
// =====================================================================
#include "kontrol.h"
#include "config.h"
#define LGFX_USE_V1
#include <LovyanGFX.hpp>   // I2C: dokunmatikle ayni hat, LovyanGFX surucusu kilitli (iki cekirdekten guvenli)
#include <Preferences.h>
#include "esp_task_wdt.h"

static portMUX_TYPE kilit = portMUX_INITIALIZER_UNLOCKED;
static Preferences prefs;
static bool adsOk = false;

// ---------------------------------------------------------------------
//  Paylasilan veriler (kilit ile korunur)
// ---------------------------------------------------------------------
struct HavyaKomut { bool acik; int hedef; bool acilisUyku; };   // acilisUyku: enerji gelince kaldirilana kadar uyku sicakligi

static HavyaKomut  kHavya[2]  = { {false, HAVYA_VARSAYILAN, false}, {false, HAVYA_VARSAYILAN, false} };
static bool        kShAcik    = false;
static int         kShHedef   = SH_VARSAYILAN;
static int         kShFan     = SH_FAN_VARSAYILAN;
static uint32_t    kFanOnizle = 0;                 // 0: yok; degilse onizleme baslangici (millis)
static EmmeMod     kEmmeMod   = EMME_OTO;
static bool        kSifirla   = false;
static volatile int  kGuc     = GUC_VARSAYILAN;    // havya guc siniri (%), ayarlardan
// Olcum sirasi: ekran cizilirken ya da dokunmatik okunurken havya okumasi birkac derece kayiyor.
// Arayuz islerini iki olcumun arasina sigdirir (ekranIsiBasla); sigmayan is olcume denk gelirse
// o okuma kullanilmaz, oncekiyle devam edilir (en fazla OLCUM_ATLA_EN_COK kez ust uste).
static volatile bool     kOlcumde      = false;
static volatile uint32_t kSonrakiOlcum = 0;        // millis
static volatile bool     kEkranMesgul  = false;
static volatile bool kRitim   = true;              // calisma ritmini ogrenerek bekleme (ayarlardan acilip kapanir)
static int         kTestKanal = 0;
static int         kTestYuzde = 0;
static uint32_t    kTestBas   = 0;
static PidAyar     kPid[3]    = { {false, 8.0f, 0.3f, 0.0f},
                                  {false, 8.0f, 0.3f, 0.0f},
                                  {true,  0.55f, 0.14f, 0.6f} };
static Kalibrasyon kKal[2];
static Duzeltme    kDuz[3];                        // havya 1, havya 2, sicak hava
static bool        kShKalib   = false;
static bool        kOtoBasla  = false;
static OtoBilgi    bOto       = { OTO_YOK, 0, {true, 0, 0, 0}, "" };
static const PidAyar SH_PID_FABRIKA = {true, 0.55f, 0.14f, 0.6f};

static HavyaBilgi  bHavya[2];
static ShBilgi     bSh;
static bool        bEmme = false;

// Orijinal V4.2 havya projesinin kalibrasyonu (ADC 200/280/360 -> mV, 5V referans)
static const Kalibrasyon VARSAYILAN_KAL = { {0.0f, 977.5f, 1368.5f, 1759.5f},
                                            {21.0f, 216.0f, 308.0f, 390.0f} };

// ---------------------------------------------------------------------
//  Gorevin kendi durumu (sadece kontrol gorevi kullanir)
// ---------------------------------------------------------------------
struct HavyaIc {
  HavyaDurum durum = HV_KAPALI;
  float ham = 0, hamOrt = 0;    // duzeltmesiz sicaklik ve ortalamasi
  float sic = 0, mv = 0, oncekiSic = 0, integral = 0;
  int yuzde = 0;
  float guc = 0;                // verilecek guc (%), kusuratli
  float darbeArtik = 0;         // verilemeyen kisa darbe (ms), sonraki pencereye kalir
  int etkinHedef = 0;
  bool standda = false;
  uint32_t standaGirdi = 0;
  bool disarida = false;        // kanal acikken standdan kalkmisti: standa konunca yavas inis baslar
  uint32_t inisBas = 0;         // yavas inisin baslangici
  float inisSic = 0;            // yavas inisin basladigi sicaklik
  uint8_t ritim = 0;            // bu moladaki bekleme bicimi: 0 belirsiz, 1 tempolu, 2 kisa mola, 3 seyrek
  float ritimBekle = 0;         // sn, bu kadar sabit sicaklikta bekler
  float mola[3] = {0, 0, 0};    // son molalar (sn), en yenisi basta
  uint8_t molaSay = 0;
  bool molada = false;
  uint32_t kalkis = 0;          // standdan son kaldirilis
  float yeniMola = 0;           // biten mola; RITIM_YOKLAMA_MS disarida kalinca kaydedilir
  bool acilisKarar = false;    // acilista stand durumuna bakildi mi
  int sonHedef = -1;
  bool hazirBiplendi = false;
  bool tamGuc = false;
  uint32_t tamGucBas = 0;
  float tamGucSic = 0;
  bool sogukIzle = false;       // soguk isinma kontrolu
  float kapaliMinSic = 1000;    // kapaliyken gorulen en dusuk sicaklik
  uint32_t kapaliAlarmBip = 0;
  float sogukBasSic = 0;
  float sogukEnerji = 0;
  int i2cHata = 0;
  int ucYokSay = 0;             // art arda kac olcumdur uc takili degil
  const char *hata = "";
};

struct OtoIc {
  bool aktif = false;
  bool yuksek = true;           // role durumu: isitiyor mu
  uint32_t bas = 0, sonYukselis = 0;
  int cevrim = 0;
  float enUst = 0, enAlt = 0, topSure = 0, topGenlik = 0;
  int say = 0;
};
static OtoIc oto;

struct ShIc {
  ShDurum durum = SH_KAPALI;
  float hamSic = 0, hamOrt = 0;  // duzeltmesiz (suzulmus) sicaklik ve ortalamasi
  bool sinirda = false;
  float sic = 0, oncekiSic = 0, integral = 0;
  bool sicGecerli = false;
  int yuzde = 0;
  bool fan = true;          // acilista fan acik baslar, sicaklik okunana kadar
  uint32_t fanBas = 0;
  int fanHiz = 100;         // uygulanan hiz (%)
  float sonHam = -1;        // donmus sensor kontrolu
  uint32_t hamDegisti = 0;
  uint32_t sogukBas = 0;    // sicaklik en son ne zaman SOGUMA ustundeydi
  bool onizliyor = false;   // fan sadece hiz onizlemesi icin donuyor
  bool isitIzin = false;
  bool standda = false;
  int okumaHata = 0;
  int sonHedef = -1;
  bool hazirBiplendi = false;
  bool tamGuc = false;
  uint32_t tamGucBas = 0;
  float tamGucSic = 0;
  const char *hata = "";
  float ham[SH_FILTRE_N] = {0};   // son ham okumalar (medyan icin)
  int hamSay = 0, hamYer = 0;
  bool reedSon = false;           // reed ham durumu
  uint32_t reedDegisti = 0;
};

static HavyaIc hv[2];
static ShIc    sh;
static bool    emmeCikis = false;
static uint32_t emmeSonAktif = 0;
static bool    emmeHicAktifOlmadi = true;

// Buzzer
static int      bipKalan = 0;
static bool     bipAcik  = false;
static uint32_t bipZaman = 0;

static void bip(int adet) { bipKalan += adet; }   // sadece kontrol gorevinden
static volatile int disBip = 0;                      // arayuzden gelen bip istekleri
void bipIste(int adet) { disBip += adet; }

// ---------------------------------------------------------------------
//  Dusuk seviye: pinler, ADS1115, MAX6675
// ---------------------------------------------------------------------
// Kol fani hizi (0..100). Cikis LOW iken fan calisir; %100'de cikis hep LOW, %0'da hep HIGH.
static void fanYaz(int yuzde)
{
  static int son = -1;
  yuzde = constrain(yuzde, 0, 100);
  if (yuzde == son) return;
  son = yuzde;
  const uint32_t TAM = 1023;                       // 10 bit
  uint32_t yuksek;                                 // cikisin HIGH (fan kapali) kaldigi kisim
  if (yuzde >= 100)     yuksek = 0;
  else if (yuzde <= 0)  yuksek = TAM;
  else {
    float acik = yuzde / 100.0f + SH_FAN_GECIKME_US * 1e-6f * SH_FAN_PWM_HZ;   // gec acilma payi
    if (acik > 1.0f) acik = 1.0f;
    yuksek = (uint32_t)((1.0f - acik) * TAM + 0.5f);
  }
  ledcWrite(PIN_KOL_FAN, yuksek);
}

static void cikislariYaz(bool h1, bool h2, bool ssr, int fanHiz, bool emme)
{
  digitalWrite(PIN_HAVYA1, h1 ? LOW : HIGH);
  digitalWrite(PIN_HAVYA2, h2 ? LOW : HIGH);
  digitalWrite(PIN_SSR, ssr ? HIGH : LOW);
  fanYaz(fanHiz);
  digitalWrite(PIN_EMME_ROLE, emme ? HIGH : LOW);
}

// ADS1115 tek okuma: +-4.096 V, 860 SPS. Her adimda I2C hatasi kontrol edilir.
static bool adsOku(uint8_t kanal, float &mv)
{
  uint16_t cfg = 0x8000                      // donusumu baslat
               | ((uint16_t)(4 + kanal) << 12)  // tek uclu AINx
               | (1 << 9)                    // PGA +-4.096 V
               | (1 << 8)                    // tek seferlik mod
               | (7 << 5)                    // 860 SPS
               | 0x0003;                     // karsilastirici kapali

  uint8_t yaz[3] = {0x01, (uint8_t)(cfg >> 8), (uint8_t)(cfg & 0xFF)};
  if (!lgfx::i2c::transactionWrite(I2C_PORT, ADS_ADRES, yaz, 3).has_value()) return false;

  uint32_t t0 = micros();
  delayMicroseconds(1100);
  uint8_t reg, b[2];
  while (true) {
    reg = 0x01;
    if (!lgfx::i2c::transactionWriteRead(I2C_PORT, ADS_ADRES, &reg, 1, b, 2).has_value()) return false;
    if (b[0] & 0x80) break;                  // donusum bitti
    if (micros() - t0 > 5000) return false;
    delayMicroseconds(100);
  }

  reg = 0x00;
  if (!lgfx::i2c::transactionWriteRead(I2C_PORT, ADS_ADRES, &reg, 1, b, 2).has_value()) return false;
  int16_t ham = (int16_t)(((uint16_t)b[0] << 8) | b[1]);
  mv = ham * 0.125f;
  return true;
}

// MAX6675: 16 bit okur. Modul yoksa ya da bozuksa false doner.
static bool maxOku(float &c, bool &tcAcik)
{
  digitalWrite(PIN_MAX_CS, LOW);
  delayMicroseconds(2);
  uint16_t v = 0;
  for (int i = 15; i >= 0; i--) {
    if (digitalRead(PIN_MAX_SO)) v |= (1 << i);
    digitalWrite(PIN_MAX_SCK, HIGH);
    delayMicroseconds(1);
    digitalWrite(PIN_MAX_SCK, LOW);
    delayMicroseconds(1);
  }
  digitalWrite(PIN_MAX_CS, HIGH);

  if (v == 0x0000 || v == 0xFFFF || (v & 0x0002)) return false;   // baglanti yok / gecersiz
  tcAcik = (v & 0x0004) != 0;
  c = (v >> 3) * 0.25f;
  return true;
}

static float mvToC(const Kalibrasyon &k, float mv)
{
  int i = 1;
  while (i < 3 && mv > k.mv[i]) i++;
  float m0 = k.mv[i - 1], m1 = k.mv[i];
  float c0 = k.c[i - 1],  c1 = k.c[i];
  if (m1 - m0 < 1.0f) return c1;
  return c0 + (mv - m0) * (c1 - c0) / (m1 - m0);
}

// Kalibrasyon duzeltmesi. Olculen noktalar arasinda fark dogrusal degisir;
// ilk noktanin altinda oda sicakligina dogru sifira iner, son noktanin ustunde ayni oranla surer.
static float duzelt(const Duzeltme &z, float x)
{
  float px = KAL_ODA, pf = 0;             // onceki nokta: oda sicakligi, fark 0
  bool ilk = true;
  float sx = 0, sf = 0;
  for (int i = 0; i < KAL_NOKTA_SAYISI; i++) {
    if (!z.n[i].var) continue;
    float nx = z.n[i].ham, nf = z.n[i].gercek - z.n[i].ham;
    if (x <= nx) {
      if (nx - px < 1.0f) return x + nf;
      float o = (x - px) / (nx - px);
      if (ilk && o < 0) o = 0;            // odanin altinda duzeltme yok
      return x + pf + o * (nf - pf);
    }
    px = nx; pf = nf; sx = nx; sf = nf; ilk = false;
  }
  if (ilk) return x;                      // hic nokta yok
  return x + sf * (x - KAL_ODA) / (sx - KAL_ODA);
}

static float kisitla(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

// ---------------------------------------------------------------------
//  Havya kontrolu (her pencerede bir kez)
// ---------------------------------------------------------------------
static void havyaHata(HavyaIc &h, const char *mesaj)
{
  if (h.durum != HV_HATA) bip(3);
  h.durum = HV_HATA;
  h.hata = mesaj;
  h.yuzde = 0;
  h.integral = 0;
}

// Son molalardan calisma ritmini cikarir (en az 2 mola gerekir, molalar birbirini tutmuyorsa belirsiz)
static void ritimSec(HavyaIc &h)
{
  h.ritim = 0;
  h.ritimBekle = 0;
  if (!kRitim || h.molaSay < 2) return;            // ritim modu kapaliysa hep ayni kademeli inis
  float az = h.mola[0], cok = h.mola[0];
  for (int i = 1; i < h.molaSay; i++) { az = min(az, h.mola[i]); cok = max(cok, h.mola[i]); }
  if (cok < RITIM_KISA_SN)       { h.ritim = 1; h.ritimBekle = constrain(cok * 1.5f + 10, (float)RITIM_KISA_BEKLE_EN_AZ, (float)RITIM_KISA_BEKLE_EN_COK); }
  else if (az >= RITIM_UZUN_SN)  { h.ritim = 3; }
  else if (az >= RITIM_KISA_SN && cok <= RITIM_ORTA_EN_SN && cok <= 2.5f * az) {
    h.ritim = 2;
    h.ritimBekle = min(cok * 1.2f + 15, (float)RITIM_ORTA_EN_SN);
  }
}

// Standdaki havyanin su anki bekleme sicakligi
static int beklemeSicakligi(HavyaIc &h, uint32_t simdi)
{
  if (h.inisSic <= HAVYA_UYKU || h.ritim == 3) return HAVYA_UYKU;
  float sn = (simdi - h.inisBas) / 1000.0f, s;
  if (h.ritim == 0) {
    float yavas = min(sn, HAVYA_INIS_YAVAS_DK * 60.0f);
    s = h.inisSic - HAVYA_INIS_ILK - HAVYA_INIS_YAVAS * yavas / 60 - HAVYA_INIS_HIZLI * (sn - yavas) / 60;
  } else {
    s = h.ritim == 1 ? h.inisSic - RITIM_KISA_DUS : min(h.inisSic, (float)RITIM_ORTA_SIC);
    if (sn > h.ritimBekle) s -= HAVYA_INIS_HIZLI * (sn - h.ritimBekle) / 60;
  }
  if (s > HAVYA_UYKU) return (int)s;
  if (sn > 1) h.inisSic = 0;                       // inis bitti, uykuda
  return HAVYA_UYKU;
}

// Guc yuzdesini bu penceredeki isitma suresine (ms) cevirir. Tam sayiya sigmayan kisim sonraki pencereye kalir,
// boylece %1-2 gibi kucuk gucler de dogru verilir.
static int darbeSuresi(HavyaIc &h, float yuzde, int kalan)
{
  if (yuzde <= 0) { h.darbeArtik = 0; return 0; }
  const float ms = min(yuzde * kalan / 100.0f + h.darbeArtik, (float)kalan);
  const int on = ms < HAVYA_EN_AZ_DARBE ? 0 : (int)ms;
  h.darbeArtik = min(ms - on, (float)HAVYA_EN_AZ_DARBE);
  return on;
}

static void havyaGuncelle(int n, bool okumaOk, float mv, const HavyaKomut &k,
                          const PidAyar &p, const Kalibrasyon &kal, const Duzeltme &duz, uint32_t simdi)
{
  HavyaIc &h = hv[n];

  if (okumaOk) {
    h.i2cHata = 0;
    h.mv = mv;
    if (mv < HAVYA_UC_YOK_MV) {
      h.ham = mvToC(kal, mv);
      if (fabsf(h.ham - h.hamOrt) > 12) h.hamOrt = h.ham;      // buyuk degisim: ortalamayi yenile
      else                              h.hamOrt += 0.02f * (h.ham - h.hamOrt);   // ~2.5 sn
      h.sic = duzelt(duz, h.ham);
    }
  } else {
    h.i2cHata++;
  }

  if (!k.acik) {
    // kapaliyken de uc takili mi gosterilsin
    h.durum = (okumaOk && mv >= HAVYA_UC_YOK_MV) ? HV_UC_YOK : HV_KAPALI;
    h.hata = "";
    // DONANIM ARIZASI ALARMI: kanal kapaliyken uc isiniyorsa surucu (BC337/MOSFET)
    // arizalidir; yazilim isiticiyi kesemez, sadece uyarir.
    if (okumaOk && mv < HAVYA_UC_YOK_MV) {
      if (h.sic < h.kapaliMinSic) h.kapaliMinSic = h.sic;
      if (h.sic > h.kapaliMinSic + HAVYA_KAPALI_ISINMA && h.sic > 60) {
        h.durum = HV_HATA;
        h.hata = "KAPALI AMA ISINIYOR - FISI CEK!";
        if (simdi - h.kapaliAlarmBip > 2000) { bip(3); h.kapaliAlarmBip = simdi; }
      }
    } else {
      h.kapaliMinSic = 1000;     // uc cikarildi: yeniden basla
    }
    h.yuzde = 0;
    h.integral = 0;
    h.tamGuc = false;
    h.sogukIzle = false;
    h.hazirBiplendi = false;
    h.etkinHedef = 0;
    h.disarida = false;          // kanal standdayken acilirsa dogrudan uyku sicakligi
    h.inisSic = 0;
    h.molaSay = 0; h.molada = false; h.yeniMola = 0;   // kapatildi: ritim bastan ogrenilir
    h.standaGirdi = simdi;       // standdayken BASLAT'a basilirsa kis uykusu suresi o andan sayilir
    return;
  }

  h.kapaliMinSic = 1000;       // acik: kapali-isinma izleme sifirlanir
  if (h.durum == HV_HATA) { h.yuzde = 0; return; }

  if (!adsOk)                   { havyaHata(h, "ADS1115 bulunamadi"); return; }
  if (h.i2cHata >= I2C_HATA_SINIRI) { havyaHata(h, "ADS1115 iletisim hatasi"); return; }
  if (!okumaOk)                 { h.yuzde = 0; return; }   // tek hatada bu pencere isitma yok

  if (mv >= HAVYA_UC_YOK_MV) {
    h.durum = HV_UC_YOK;
    h.yuzde = 0;
    h.integral = 0;
    h.tamGuc = false;
    return;
  }

  float t = h.sic;
  if (t > HAVYA_ASIRI || h.ham > HAVYA_HAM_ASIRI) { havyaHata(h, "asiri sicaklik"); return; }

  // Etkin hedef: standdaysa yavasca uyku sicakligina iner, cok uzun kaldiysa 0
  int hedef = k.hedef;
  bool uyku = h.standda || k.acilisUyku;
  if (k.acilisUyku && !h.acilisKarar) hedef = 0;                                // acilis: stand okunana kadar isitma yok
  else if (k.acilisUyku && !h.standda && hedef > HAVYA_UYKU) hedef = HAVYA_UYKU; // acilis: kaldirilana kadar uyku
  if (h.standda) {
    // Calisirken standa kondu: bekleme bicimi son molalara gore secilir.
    // Standda hicbir zaman o anki sicakligin ustune isitmaz.
    if (h.disarida) {
      h.disarida = false;
      if (h.molada && simdi - h.kalkis < RITIM_YOKLAMA_MS) {                 // yoklama: ayni mola suruyor
        h.yeniMola = 0;
        h.standaGirdi = h.inisBas;                                           // kis uykusu suresi de surer
      }
      else { h.inisBas = simdi; h.inisSic = min(t, (float)k.hedef); h.molada = true; ritimSec(h); }
    }
    const int bekleme = beklemeSicakligi(h, simdi);
    if (simdi - h.standaGirdi > (uint32_t)HAVYA_UYKU_KAPAT_DK * 60000UL) hedef = 0;
    else if (hedef > bekleme) hedef = bekleme;
  } else if (!k.acilisUyku) {
    if (!h.disarida) {                             // simdi kaldirildi
      h.disarida = true;
      h.kalkis = simdi;
      h.yeniMola = h.molada ? (simdi - h.inisBas) / 1000.0f : 0;
    } else if (h.yeniMola > 0 && simdi - h.kalkis >= RITIM_YOKLAMA_MS) {
      if (h.yeniMola > HAVYA_UYKU_KAPAT_DK * 60.0f) h.molaSay = 0;           // cok uzun ara: ritim unutulur
      else if (h.yeniMola >= RITIM_EN_AZ_SN) {
        h.mola[2] = h.mola[1]; h.mola[1] = h.mola[0]; h.mola[0] = h.yeniMola;
        if (h.molaSay < 3) h.molaSay++;
      }
      h.yeniMola = 0;
      h.molada = false;
    }
  }
  h.etkinHedef = hedef;

  if (k.hedef != h.sonHedef) { h.sonHedef = k.hedef; h.hazirBiplendi = false; }

  // Guc hesabi
  float guc = 0;
  if (hedef > 0) {
    float e = hedef - t;
    if (!p.pid) {
      const float tutma = max(0.0f, (hedef - 25) * HAVYA_TUTMA);
      if (e > HAVYA_YAKIN)       { h.integral = tutma; guc = 100; }           // uzakta: tam guc
      else if (e < -HAVYA_YAKIN) { h.integral = tutma; }                      // soguyor
      else {
        h.integral = kisitla(h.integral + HAVYA_KI * e * (HAVYA_PENCERE_MS / 1000.0f), 0, kGuc);
        guc = kisitla(HAVYA_KP * e + h.integral, 0, 100);
      }
    } else {
      const float dt = HAVYA_PENCERE_MS / 1000.0f;
      h.integral = kisitla(h.integral + p.ki * e * dt, 0, 100);
      float d = (t - h.oncekiSic) / dt;
      guc = kisitla(p.kp * e + h.integral - p.kd * d, 0, 100);
    }
  } else {
    h.integral = 0;
  }
  h.oncekiSic = t;
  guc = min(guc, (float)kGuc);              // sigorta / SMPS korumasi
  h.guc = guc;
  const int duty = (int)(guc + 0.5f);

  // Soguk isinma kontrolu: TC takili kalir (hep oda sicakligi) ya da kisa devre
  // olursa havya sinirsiz isinmasin. Guc sinirindan bagimsiz, verilen enerjiye bakar.
  if (t < HAVYA_SOGUK_SINIR && duty > 0) {
    if (!h.sogukIzle) { h.sogukIzle = true; h.sogukBasSic = t; h.sogukEnerji = 0; }
    h.sogukEnerji += duty * (HAVYA_PENCERE_MS / 1000.0f);
    if (h.sogukEnerji >= HAVYA_SOGUK_ENERJI) {
      if (t - h.sogukBasSic < HAVYA_SOGUK_MIN_ARTIS) { havyaHata(h, "sicaklik artmiyor - TC arizasi?"); return; }
      h.sogukIzle = false;                       // artiyor: yeni pencereyle tekrar izle
    }
  } else {
    h.sogukIzle = false;
  }
  h.yuzde = duty;

  // Isinma kontrolu: uzun sure tam guc verip isinmiyorsa sensor ya da isitici arizali
  if (duty >= kGuc - 5) {          // guc siniri varken de calissin
    if (!h.tamGuc) {
      h.tamGuc = true; h.tamGucBas = simdi; h.tamGucSic = t;
    } else if (simdi - h.tamGucBas > HAVYA_ISINMA_KONTROL_MS) {
      if (t - h.tamGucSic < HAVYA_ISINMA_MIN_ARTIS) { havyaHata(h, "isinmiyor (sensor/isitici?)"); return; }
      h.tamGucBas = simdi; h.tamGucSic = t;
    }
  } else {
    h.tamGuc = false;
  }

  // Durum
  if (uyku) {
    h.durum = HV_UYKU;
    if (fabsf(t - k.hedef) > HAZIR_BIP_FARK) h.hazirBiplendi = false;   // uyaninca hedefe ulasma bipi tekrar calsin
  } else if (fabsf(t - hedef) <= (h.durum == HV_HAZIR && h.hazirBiplendi ? HAVYA_HAZIR_CIKIS : HAVYA_HAZIR_BANT)) {
    h.durum = HV_HAZIR;
    if (!h.hazirBiplendi) { bip(1); h.hazirBiplendi = true; }
  } else {
    h.durum = HV_ISINIYOR;
  }
}

// ---------------------------------------------------------------------
//  Sicak hava kontrolu (her 250 ms)
// ---------------------------------------------------------------------
static void shHata(const char *mesaj)
{
  if (sh.durum != SH_HATA) bip(3);
  sh.durum = SH_HATA;
  sh.hata = mesaj;
  sh.yuzde = 0;
  sh.integral = 0;
}

// Az havada isitici cabuk asiri isinir: fan dustukce guc ve en yuksek sicaklik sinirlanir.
int shHedefSiniri(int fanYuzde) { return fanYuzde < SH_AZ_HAVA_FAN ? SH_AZ_HAVA_MAX : SH_MAX; }

static int shGucSiniri(int fanYuzde)
{
  if (fanYuzde >= 100) return SH_MAX_YUZDE;
  int g = SH_MIN_FAN_GUC + (100 - SH_MIN_FAN_GUC) * (fanYuzde - SH_FAN_MIN) / (100 - SH_FAN_MIN);
  return min(constrain(g, 0, 100), SH_MAX_YUZDE);
}

// ---- OTO PID (role yontemi) ----
// Isitici tam ac / tam kapat ile OTO_HEDEF etrafinda salindirilir. Salinimin suresi ve
// genliginden PID degerleri hesaplanir (Ziegler-Nichols; integral sinirda birikmedigi icin tasma az).
static void otoBitir(OtoDurum d, const char *mesaj)
{
  oto.aktif = false;
  portENTER_CRITICAL(&kilit);
  kShAcik = false;
  bOto.durum = d; bOto.mesaj = mesaj;
  portEXIT_CRITICAL(&kilit);
  bip(d == OTO_BITTI ? 2 : 3);
}

static bool otoAdim(uint32_t simdi)
{
  float t = sh.hamSic;
  if (t > OTO_ASIRI)                    { otoBitir(OTO_IPTAL, "cok isindi"); return false; }
  if (simdi - oto.bas > OTO_SURE_MS)    { otoBitir(OTO_IPTAL, "sure doldu"); return false; }
  if (t > oto.enUst) oto.enUst = t;
  if (t < oto.enAlt) oto.enAlt = t;

  if (oto.yuksek && t > OTO_HEDEF + OTO_HIST) {
    oto.yuksek = false;
  } else if (!oto.yuksek && t < OTO_HEDEF - OTO_HIST) {
    oto.yuksek = true;
    // iki yukselis arasi = bir tam salinim
    if (oto.cevrim >= 2) {                      // ilk salinim isinma etkisi tasir, sayma
      oto.topSure   += (simdi - oto.sonYukselis) / 1000.0f;
      oto.topGenlik += (oto.enUst - oto.enAlt) / 2;
      oto.say++;
    }
    oto.sonYukselis = simdi;
    oto.cevrim++;
    oto.enUst = oto.enAlt = t;
    portENTER_CRITICAL(&kilit); bOto.durum = OTO_OLCUYOR; bOto.cevrim = oto.cevrim; portEXIT_CRITICAL(&kilit);
    if (oto.say >= OTO_CEVRIM - 1) {
      float Tu = oto.topSure / oto.say, a = oto.topGenlik / oto.say;
      if (Tu < 1.0f || Tu > 60.0f || a < 2.5f) { otoBitir(OTO_IPTAL, "olcum tutarsiz"); return false; }
      float D  = shGucSiniri(SH_KAL_FAN) / 2.0f;
      float Ku = 4 * D / (3.14159f * a);
      PidAyar y;
      y.pid = true;
      y.kp = kisitla(OTO_KP * Ku, 0.15f, 3.0f);
      y.ki = kisitla(y.kp / (OTO_TI * Tu), 0.02f, 0.5f);
      y.kd = kisitla(y.kp * OTO_TD * Tu, 0.0f, 5.0f);
      portENTER_CRITICAL(&kilit); kPid[2] = y; bOto.pid = y; portEXIT_CRITICAL(&kilit);
      otoBitir(OTO_BITTI, "");
      return false;
    }
  }
  return oto.yuksek;
}

static void shGuncelle(bool acik, int hedef, int fanAyar, bool fanOnizle, const PidAyar &p,
                       const Duzeltme &duz, bool test, bool sadeceFan, int testYuzde, uint32_t simdi)
{
  hedef = min(hedef, shHedefSiniri(fanAyar));
  sh.sinirda = false;
  int istenenHiz = 100;             // soguturken, standda, hatada ve testte hep tam hiz
  // Sensor
  float c; bool tcAcik;
  if (maxOku(c, tcAcik)) {
    if (tcAcik) { sh.okumaHata++; }
    else {
      sh.okumaHata = 0;
      if (c != sh.sonHam) { sh.sonHam = c; sh.hamDegisti = simdi; }
      // Medyan filtre: tek tuk sicramalari atar
      sh.ham[sh.hamYer] = c;
      sh.hamYer = (sh.hamYer + 1) % SH_FILTRE_N;
      if (sh.hamSay < SH_FILTRE_N) sh.hamSay++;
      float s[SH_FILTRE_N];
      for (int i = 0; i < sh.hamSay; i++) s[i] = sh.ham[i];
      for (int i = 1; i < sh.hamSay; i++) {            // kucuk dizi: ekleme siralamasi
        float v = s[i]; int j = i - 1;
        while (j >= 0 && s[j] > v) { s[j + 1] = s[j]; j--; }
        s[j + 1] = v;
      }
      float med = s[sh.hamSay / 2];
      // Yumusatma (ilk okumada dogrudan al)
      sh.hamSic = sh.sicGecerli ? sh.hamSic + SH_FILTRE_ALFA * (med - sh.hamSic) : med;
      // Guvenlik: ham okuma kesin asiri ise filtreyi bekleme
      if (med > SH_ASIRI) sh.hamSic = med;
      if (!sh.sicGecerli || fabsf(sh.hamSic - sh.hamOrt) > 20) sh.hamOrt = sh.hamSic;
      else sh.hamOrt += 0.03f * (sh.hamSic - sh.hamOrt);       // ~8 sn
      sh.sicGecerli = true;
      sh.sic = duzelt(duz, sh.hamSic);
    }
  } else {
    sh.okumaHata++;
  }
  // Reed: kisa titresimleri yok say
  bool reed = (digitalRead(PIN_REED) == LOW);
  if (reed != sh.reedSon) { sh.reedSon = reed; sh.reedDegisti = simdi; }
  if (simdi - sh.reedDegisti >= SH_REED_MS) sh.standda = reed;

  bool istenenFan = false;
  sh.isitIzin = false;
  bool onizlemeydi = sh.onizliyor;

  if (test) {
    // Test: sensoru dikkate almadan sabit guc (ampulle deneme icin)
    istenenFan = true;
    sh.durum = SH_TEST;
    sh.yuzde = sadeceFan ? 0 : min(testYuzde, SH_MAX_YUZDE);
  } else if (sh.durum == SH_HATA && acik) {
    sh.yuzde = 0;
    istenenFan = true;                               // hata varken fan dursun mu? hayir, sogutsun
  } else {
    if (sh.durum == SH_HATA || sh.durum == SH_TEST) {   // kapatildi: hata temizlenir
      sh.durum = SH_KAPALI;
      sh.hata = "";
    }

    if (acik && sh.okumaHata >= 3)            shHata("sensor (MAX6675) okunamiyor");
    else if (acik && (sh.hamSic > SH_ASIRI || sh.sic > SH_ASIRI)) shHata("asiri sicaklik");

    if (sh.durum == SH_HATA) {
      sh.yuzde = 0;
      istenenFan = true;
    } else if (acik && !sh.standda) {
      if (sh.durum != SH_FAN_BASLIYOR && sh.durum != SH_ISINIYOR && sh.durum != SH_HAZIR) {
        sh.durum = SH_FAN_BASLIYOR;
        sh.integral = 0;
        sh.tamGuc = false;
      }
      istenenFan = true;

      if (hedef != sh.sonHedef) { sh.sonHedef = hedef; sh.hazirBiplendi = false; }

      if (sh.durum == SH_FAN_BASLIYOR && sh.fan && simdi - sh.fanBas >= SH_FAN_ONCE_MS)
        sh.durum = SH_ISINIYOR;

      if (sh.durum == SH_ISINIYOR || sh.durum == SH_HAZIR) {
        // PID (sadece isitma asamasinda; fan on-calismasinda integral birikmesin)
        const float dt = SH_OKUMA_MS / 1000.0f;
        float e = hedef - sh.sic;
        float kalan = (sh.fanHiz < SH_AZ_HAVA_FAN ? SH_HAM_SINIR_AZ_HAVA : SH_HAM_SINIR) - sh.hamSic;
        sh.sinirda = (kalan < 12 && e > SH_HAZIR_BANT);   // kolun siniri hedeften once geldi
        e = min(e, kalan);
        float d = (sh.sic - sh.oncekiSic) / dt;
        int sinir = shGucSiniri(sh.fanHiz);
        // Integral hizla isinirken birikmez, tahmini tutma gucunden baslar; yaklasinca gercek degeri bulur.
        // Hedefin ustundeyken her zaman azalabilir (yoksa hep hedefin ustunde salinir).
        const float cikis = p.kp * e + sh.integral - p.kd * d;
        if (e > SH_YAKIN && d > SH_HIZLI) sh.integral = max(sh.integral, kisitla((hedef - 25) * SH_TUTMA, 0, sinir));
        else if (!(cikis >= sinir && e > 0)) sh.integral = kisitla(sh.integral + p.ki * max(e, -SH_YAKIN) * dt, 0, sinir);
        int duty = p.pid ? (int)kisitla(p.kp * e + sh.integral - p.kd * d, 0, 100)
                         : ((sh.sic < hedef - 1) ? 100 : 0);
        sh.oncekiSic = sh.sic;
        const bool otoVar = oto.aktif;                       // otoAdim bitince aktif'i kapatir
        if (otoVar) duty = otoAdim(simdi) ? 100 : 0;         // OTO PID: role ile salindir
        sh.yuzde = min(duty, sinir);

        if (fabsf(sh.sic - hedef) <= SH_HAZIR_BANT) {
          sh.durum = SH_HAZIR;
          if (!sh.hazirBiplendi && !otoVar) { bip(1); sh.hazirBiplendi = true; }
        } else {
          sh.durum = SH_ISINIYOR;
        }

#if !SH_DENEME
        if (duty >= min(95, sinir)) {           // istenen guc sinirda: sicaklik artmali
          uint32_t sure = (sh.tamGucSic < SH_SOGUK_SINIR) ? SH_SOGUK_KONTROL_MS : SH_ISINMA_KONTROL_MS;
          if (!sh.tamGuc) { sh.tamGuc = true; sh.tamGucBas = simdi; sh.tamGucSic = sh.sic; }
          else if (simdi - sh.tamGucBas > sure) {
            if (sh.sic - sh.tamGucSic < SH_ISINMA_MIN_ARTIS && sh.sic < SH_DOYMA_SINIR) shHata("isinmiyor (sensor/isitici?)");
            else { sh.tamGucBas = simdi; sh.tamGucSic = sh.sic; }
          }
        } else {
          sh.tamGuc = false;
        }
        // Gercek termokupl hep biraz oynar; isitirken hic oynamiyorsa okuma donmustur
        if (sh.durum != SH_HATA && sh.yuzde >= 20) {
          if (simdi - sh.hamDegisti > SH_DONUK_MS) shHata("sensor donmus");
        } else if (sh.yuzde < 20) sh.hamDegisti = simdi;
#endif
      } else {
        sh.yuzde = 0;      // fan on-calisma suresi dolmadan isitma yok
        sh.integral = 0;
        sh.oncekiSic = sh.sic;
      }
    } else {
      // Kapali ya da standda: isitma yok, sicaksa fan sogutur
      if (!acik || fabsf(sh.sic - hedef) > HAZIR_BIP_FARK) sh.hazirBiplendi = false;   // yeniden isininca bip tekrar calsin
      sh.yuzde = 0;
      sh.integral = 0;
      sh.tamGuc = false;
      // Fan calisiyorsa SOGUMA altinda SH_SOGUMA_BEKLE_MS kalana kadar doner. Durduktan sonra
      // icerideki isi sicakligi biraz yukseltir; SOGUMA_TEKRAR'a kadar bu normaldir, fan acilmaz.
      if (sh.sicGecerli && sh.sic >= SH_SOGUMA) sh.sogukBas = simdi;
      bool sicak = !sh.sicGecerli ||
                   ((sh.fan && !sh.onizliyor) ? (simdi - sh.sogukBas < SH_SOGUMA_BEKLE_MS)
                                              : (sh.sic >= SH_SOGUMA_TEKRAR));
      istenenFan = sicak;
      sh.onizliyor = !sicak && fanOnizle;
      if (sh.onizliyor) { istenenFan = true; istenenHiz = fanAyar; }   // isitici kapali: hizi duy/hisset
      if (acik && sh.standda) sh.durum = SH_STANDDA;
      else                    sh.durum = sicak ? SH_SOGUYOR : SH_KAPALI;
    }
  }

  if (sh.durum != SH_KAPALI) sh.onizliyor = false;
  if (onizlemeydi && !sh.onizliyor && istenenFan) sh.fanBas = simdi;   // onizlemeden calismaya: kalkis suresi bastan

  // OTO PID sirasinda kol standa konursa, kapatilirsa ya da hata olursa iptal
  if (oto.aktif && (!acik || sh.standda || sh.durum == SH_HATA || test))
    otoBitir(OTO_IPTAL, sh.durum == SH_HATA ? sh.hata : (sh.standda ? "kol standda" : "durduruldu"));

  // Fan gecisi
  if (istenenFan && !sh.fan) sh.fanBas = simdi;
  sh.fan = istenenFan;

  // Fan hizi: calisirken ayarlanan hiz, ama her kalkista once tam hiz.
  // Hizlanma aninda, yavaslama yumusak (250 ms'de %5) - sicaklik kontrolu bozulmasin.
  if (sh.durum == SH_ISINIYOR || sh.durum == SH_HAZIR) istenenHiz = fanAyar;
  if (!sh.fan || simdi - sh.fanBas < SH_FAN_KALKIS_MS) istenenHiz = 100;
  if (istenenHiz >= sh.fanHiz) sh.fanHiz = istenenHiz;
  else                         sh.fanHiz = max(istenenHiz, sh.fanHiz - 5);

  // Isitma izni: fan acik ve en az SH_FAN_ONCE_MS calisiyor olmali
  bool fanHazir = sh.fan && (simdi - sh.fanBas >= SH_FAN_ONCE_MS);
  bool isitDurum = (sh.durum == SH_ISINIYOR || sh.durum == SH_HAZIR || (sh.durum == SH_TEST && !sadeceFan));
  sh.isitIzin = fanHazir && isitDurum && sh.yuzde > 0;
}

// ---------------------------------------------------------------------
//  Emme fani ve buzzer
// ---------------------------------------------------------------------
static void emmeGuncelle(EmmeMod mod, uint32_t simdi)
{
  bool aktif = false;
  for (int n = 0; n < 2; n++)
    if (hv[n].durum == HV_ISINIYOR || hv[n].durum == HV_HAZIR) aktif = true;
  if (sh.durum == SH_FAN_BASLIYOR || sh.durum == SH_ISINIYOR || sh.durum == SH_HAZIR) aktif = true;

  if (aktif) { emmeSonAktif = simdi; emmeHicAktifOlmadi = false; }

  if (mod == EMME_ACIK)        emmeCikis = true;
  else if (mod == EMME_KAPALI) emmeCikis = false;
  else emmeCikis = aktif || (!emmeHicAktifOlmadi && simdi - emmeSonAktif < EMME_GECIKME_MS);
}

static void buzzerGuncelle(uint32_t simdi)
{
  if (disBip > 0) { bipKalan += disBip; disBip = 0; }
  if (bipAcik && simdi - bipZaman >= 80) {
    ledcWriteTone(PIN_BUZZER, 0);
    bipAcik = false;
    bipZaman = simdi;
  } else if (!bipAcik && bipKalan > 0 && simdi - bipZaman >= 80) {
    ledcWriteTone(PIN_BUZZER, 2700);
    bipAcik = true;
    bipKalan--;
    bipZaman = simdi;
  }
}

// ---------------------------------------------------------------------
//  Ana kontrol gorevi
// ---------------------------------------------------------------------
static void kontrolGorevi(void *)
{
  esp_task_wdt_add(NULL);

  uint32_t shSonOkuma = 0;
  uint32_t pencereSayac = 0;
  uint32_t shPencereBas = millis();

  for (;;) {
    uint32_t pencereBas = millis();

    // ---- komutlari kopyala ----
    HavyaKomut k[2]; PidAyar p[3]; Kalibrasyon kal[2]; Duzeltme duz[3];
    bool shAcik; int shHedef, shFan; bool shOnizle; EmmeMod em; bool sifirla;
    int tKanal, tYuzde; uint32_t tBas;
    portENTER_CRITICAL(&kilit);
    k[0] = kHavya[0]; k[1] = kHavya[1];
    p[0] = kPid[0]; p[1] = kPid[1]; p[2] = kPid[2];
    kal[0] = kKal[0]; kal[1] = kKal[1];
    duz[0] = kDuz[0]; duz[1] = kDuz[1]; duz[2] = kDuz[2];
    if (kOtoBasla) {
      kOtoBasla = false;
      oto = OtoIc(); oto.aktif = true; oto.bas = pencereBas; oto.enAlt = 1000;
      kShAcik = true;
      bOto.durum = OTO_ISINIYOR; bOto.cevrim = 0; bOto.mesaj = "";
    }
    if (kSifirla) kShAcik = false;                 // hata silinince sicak hava kendiliginden baslamasin
    if (kFanOnizle && pencereBas - kFanOnizle >= SH_FAN_ONIZLE_MS) kFanOnizle = 0;
    shAcik = kShAcik; shHedef = kShHedef; shFan = (kShKalib || oto.aktif) ? SH_KAL_FAN : kShFan; shOnizle = (kFanOnizle != 0); em = kEmmeMod;
    sifirla = kSifirla; kSifirla = false;
    tKanal = kTestKanal; tYuzde = kTestYuzde; tBas = kTestBas;
    portEXIT_CRITICAL(&kilit);

    if (tKanal != 0 && pencereBas - tBas >= TEST_SURE_MS) {
      tKanal = 0;
      portENTER_CRITICAL(&kilit); kTestKanal = 0; portEXIT_CRITICAL(&kilit);
    }

    if (sifirla) {
      for (int n = 0; n < 2; n++) if (hv[n].durum == HV_HATA) { hv[n].durum = HV_KAPALI; hv[n].hata = ""; hv[n].i2cHata = 0; }
      if (sh.durum == SH_HATA) { sh.durum = SH_KAPALI; sh.hata = ""; sh.okumaHata = 0; }
    }

    // ---- 1) Olcum: iki havya da kapali ----
    digitalWrite(PIN_HAVYA1, HIGH);
    digitalWrite(PIN_HAVYA2, HIGH);
    kOlcumde = true;
    delayMicroseconds(HAVYA_OTURMA_US);
    const bool ekranVar = kEkranMesgul;            // sirasini kacirmis ekran isi suruyor

    float mv1 = 0, mv2 = 0;
    bool ok1 = adsOk && adsOku(ADS_TC1, mv1);
    bool ok2 = adsOk && adsOku(ADS_TC2, mv2);
    static float temiz1 = 0, temiz2 = 0;           // ekran bosken okunan son degerler
    static int   atlanan = OLCUM_ATLA_EN_COK;
    if (ok1 && ok2 && ekranVar && atlanan < OLCUM_ATLA_EN_COK) { atlanan++; mv1 = temiz1; mv2 = temiz2; }
    else if (ok1 && ok2) { atlanan = 0; temiz1 = mv1; temiz2 = mv2; }

    if (adsOk && (pencereSayac % ANAHTAR_OKUMA_PENCERE) == 0) {
      float a;
      for (int n = 0; n < 2; n++) {
        if (adsOku(n == 0 ? ADS_ANAHTAR1 : ADS_ANAHTAR2, a)) {
          bool st = a < ANAHTAR_STANDDA_MV;
          if (st && !hv[n].standda) hv[n].standaGirdi = millis();
          // Acilis karari (ilk saglam okumada): standda degilse havya KAPALI kalir,
          // ekrandan BASLAT'a basilana kadar isitma yok. Standdaysa uyku sicakligina isinir.
          if (k[n].acilisUyku && !hv[n].acilisKarar && millis() > 500) {
            hv[n].acilisKarar = true;
            if (!st) {
              k[n].acik = false; k[n].acilisUyku = false;
              portENTER_CRITICAL(&kilit); kHavya[n].acik = false; kHavya[n].acilisUyku = false; portEXIT_CRITICAL(&kilit);
            }
          }
          if (!st && hv[n].standda && k[n].acilisUyku) {   // standdan kaldirildi: acilis uykusu biter
            k[n].acilisUyku = false;
            portENTER_CRITICAL(&kilit); kHavya[n].acilisUyku = false; portEXIT_CRITICAL(&kilit);
          }
          hv[n].standda = st;
        }
      }
    }
    pencereSayac++;
    kSonrakiOlcum = pencereBas + HAVYA_PENCERE_MS;
    kOlcumde = false;

    // Acik kanalda uc cekildiyse kanal kapanir: uc geri takilinca kendiliginden isinmaz,
    // BASLAT'a basmak gerekir. Kisa temas kesilmeleri HAVYA_UC_YOK_KAPAT_MS boyunca beklenir.
    for (int n = 0; n < 2; n++) {
      if (n == 0 ? ok1 : ok2) hv[n].ucYokSay = ((n == 0 ? mv1 : mv2) >= HAVYA_UC_YOK_MV) ? hv[n].ucYokSay + 1 : 0;
      if (hv[n].ucYokSay < HAVYA_UC_YOK_KAPAT_MS / HAVYA_PENCERE_MS) continue;
      hv[n].ucYokSay = HAVYA_UC_YOK_KAPAT_MS / HAVYA_PENCERE_MS;      // sayac buyuyup tasmasin
      if (!k[n].acik) continue;
      k[n].acik = false; k[n].acilisUyku = false;
      portENTER_CRITICAL(&kilit); kHavya[n].acik = false; kHavya[n].acilisUyku = false; portEXIT_CRITICAL(&kilit);
    }

    uint32_t simdi = millis();
    havyaGuncelle(0, ok1, mv1, k[0], p[0], kal[0], duz[0], simdi);
    havyaGuncelle(1, ok2, mv2, k[1], p[1], kal[1], duz[1], simdi);

    // Test modu ampul/direncle deneme icindir. Yanlislikla gercek uc takiliysa
    // ve 350 C'yi gecerse test hemen durur.
    if ((tKanal == 1 && hv[0].mv < HAVYA_UC_YOK_MV && hv[0].sic > 350) ||
        (tKanal == 2 && hv[1].mv < HAVYA_UC_YOK_MV && hv[1].sic > 350) ||
        (tKanal == 3 && sh.sicGecerli && sh.sic > 350)) {
      tKanal = 0;
      portENTER_CRITICAL(&kilit); kTestKanal = 0; portEXIT_CRITICAL(&kilit);
      bip(2);
    }

    int yuzde1 = hv[0].yuzde, yuzde2 = hv[1].yuzde;
    if (tKanal == 1) { hv[0].durum = HV_TEST; yuzde1 = tYuzde; }
    if (tKanal == 2) { hv[1].durum = HV_TEST; yuzde2 = tYuzde; }

    // ---- 2) Guc fazi ----
    int kalan = HAVYA_PENCERE_MS - (int)(millis() - pencereBas);
    if (kalan < 5) kalan = 5;
    int on1 = darbeSuresi(hv[0], tKanal == 1 ? tYuzde : hv[0].yuzde > 0 ? hv[0].guc : 0, kalan);
    int on2 = darbeSuresi(hv[1], tKanal == 2 ? tYuzde : hv[1].yuzde > 0 ? hv[1].guc : 0, kalan);
#if HAVYALAR_CAKISMASIN
    if (on1 + on2 > kalan) {
      int toplam = on1 + on2;
      on1 = on1 * kalan / toplam;
      on2 = kalan - on1;
    }
#endif

    TickType_t son = xTaskGetTickCount();
    for (int ms = 0; ms < kalan; ms++) {
      uint32_t t = millis();

      if (ms == 1 && t - shSonOkuma >= SH_OKUMA_MS) {
        shSonOkuma = t;
        bool shTest = (tKanal == 3 || tKanal == 4);
        shGuncelle(shAcik, shHedef, shFan, shOnizle, p[2], duz[2], shTest, tKanal == 4, tYuzde, t);
      }
      if (ms == 2) emmeGuncelle(em, t);
      buzzerGuncelle(t);

      if (t - shPencereBas >= SH_PENCERE_MS) shPencereBas = t;
      bool ssr = sh.isitIzin && ((t - shPencereBas) < (uint32_t)sh.yuzde * SH_PENCERE_MS / 100);

      bool h1 = ms < on1;
      bool h2 = ms >= on1 && ms < on1 + on2;     // 1. havyanin hemen ardindan: olcume kadar uc dinlenir
      cikislariYaz(h1, h2, ssr, sh.fan ? sh.fanHiz : 0, emmeCikis);

      esp_task_wdt_reset();
      vTaskDelayUntil(&son, pdMS_TO_TICKS(1));
    }

    // ---- 3) Bilgileri yayinla ----
    portENTER_CRITICAL(&kilit);
    for (int n = 0; n < 2; n++) {
      bHavya[n].durum    = hv[n].durum;
      bHavya[n].calisiyor = k[n].acik;
      bHavya[n].sicaklik = hv[n].sic;
      bHavya[n].mv       = hv[n].mv;
      bHavya[n].ham      = hv[n].hamOrt;
      bHavya[n].hedef    = hv[n].etkinHedef;
      bHavya[n].ritim    = (hv[n].durum == HV_UYKU && hv[n].etkinHedef > HAVYA_UYKU) ? hv[n].ritim + 1 : 0;
      bHavya[n].yuzde    = (n == 0) ? yuzde1 : yuzde2;
      bHavya[n].standda  = hv[n].standda;
      bHavya[n].hata     = hv[n].hata;
    }
    bSh.durum    = sh.durum;
    bSh.calisiyor = shAcik;
    bSh.sicaklik = sh.sic;
    bSh.ham      = sh.hamOrt;
    bSh.sinirda  = sh.sinirda;
    bSh.hedef    = min(shHedef, shHedefSiniri(shFan));
    bSh.yuzde    = sh.isitIzin ? sh.yuzde : 0;
    bSh.standda  = sh.standda;
    bSh.fan      = sh.fan;
    bSh.fanHiz   = sh.fan ? sh.fanHiz : 0;
    bSh.hata     = sh.hata;
    bEmme        = emmeCikis;
    portEXIT_CRITICAL(&kilit);
  }
}

// ---------------------------------------------------------------------
//  Ayarlar (NVS)
// ---------------------------------------------------------------------
static bool kAcilisAcik[2] = { false, false };   // kapanmadan once havyalar calisiyor muydu

bool havyaAcilistaAcikti(int no) { return (no == 1 || no == 2) ? kAcilisAcik[no - 1] : false; }

// Noktalar akla yatkin mi: fark sinirda, hem ham hem gercek degerler artiyor
static bool duzGecerli(int kanal, const Duzeltme &z)
{
  float oh = KAL_ODA, og = KAL_ODA;
  for (int i = 0; i < KAL_NOKTA_SAYISI; i++) {
    if (!z.n[i].var) continue;
    float h = z.n[i].ham, g = z.n[i].gercek;
    if (isnan(h) || isnan(g)) return false;
    if (fabsf(h - g) > (kanal < 2 ? KAL_FARK_HAVYA : KAL_FARK_SH) + 60) return false;   // +60: ust uste kalibrasyon
    if (h < oh + 30 || g < og + 30) return false;
    oh = h; og = g;
  }
  return true;
}

static void ayarlariYukle()
{
  kKal[0] = VARSAYILAN_KAL;
  kKal[1] = VARSAYILAN_KAL;
  prefs.begin("havya", true);
  if (prefs.getBytesLength("kal0") == sizeof(Kalibrasyon)) prefs.getBytes("kal0", &kKal[0], sizeof(Kalibrasyon));
  if (prefs.getBytesLength("kal1") == sizeof(Kalibrasyon)) prefs.getBytes("kal1", &kKal[1], sizeof(Kalibrasyon));
  if (prefs.getBytesLength("pid3") == sizeof(kPid))        prefs.getBytes("pid3", kPid, sizeof(kPid));   // pid3: sicak havanin yeni PID degerleri, eski kayit okunmaz
  for (int i = 0; i < 3; i++) {
    char ad[4] = { 'd', 'z', (char)('0' + i), 0 };
    kDuz[i] = Duzeltme();
    if (prefs.getBytesLength(ad) == sizeof(Duzeltme)) prefs.getBytes(ad, &kDuz[i], sizeof(Duzeltme));
    if (!duzGecerli(i, kDuz[i])) kDuz[i] = Duzeltme();     // bozuk kayit: duzeltme yok
  }
  kHavya[0].hedef = prefs.getInt("h1", HAVYA_VARSAYILAN);
  kHavya[1].hedef = prefs.getInt("h2", HAVYA_VARSAYILAN);
  kShHedef        = prefs.getInt("sh", SH_VARSAYILAN);
  kShFan          = prefs.getInt("shfan", SH_FAN_VARSAYILAN);
  kRitim          = prefs.getBool("ritim", true);
  kGuc            = constrain(prefs.getInt("guc", GUC_VARSAYILAN), GUC_EN_AZ, GUC_EN_COK);
  kAcilisAcik[0]  = prefs.getBool("a1", false);
  kAcilisAcik[1]  = prefs.getBool("a2", false);
  int em          = prefs.getInt("emme", (int)EMME_OTO);
  if (em >= (int)EMME_OTO && em <= (int)EMME_KAPALI) kEmmeMod = (EmmeMod)em;
  prefs.end();
  // bozuk/eski kayit gelirse sinirlara cek
  kHavya[0].hedef = constrain(kHavya[0].hedef, HAVYA_MIN, HAVYA_MAX);
  kHavya[1].hedef = constrain(kHavya[1].hedef, HAVYA_MIN, HAVYA_MAX);
  kShHedef        = constrain(kShHedef, SH_MIN, SH_MAX);
  kShFan          = constrain(kShFan, SH_FAN_MIN, SH_FAN_MAX);
#if SH_DENEME
  kShHedef        = SH_MIN;          // deneme: dusuk ayarla basla
#endif
}

// Kayitli (komut) hedefleri verir - acilista arayuz bunlarla baslar
void hedefleriOku(int &h1, int &h2, int &s)
{
  portENTER_CRITICAL(&kilit);
  h1 = kHavya[0].hedef; h2 = kHavya[1].hedef; s = kShHedef;
  portEXIT_CRITICAL(&kilit);
}

// Sadece hedefleri ve emme modunu kaydeder (degisen deger yazilir, flash yorulmaz)
void hedefleriKaydet()
{
  int h1, h2, s, f; EmmeMod m; bool a1, a2;
  portENTER_CRITICAL(&kilit);
  h1 = kHavya[0].hedef; h2 = kHavya[1].hedef; s = kShHedef; f = kShFan; m = kEmmeMod;
  a1 = kHavya[0].acik;  a2 = kHavya[1].acik;
  portEXIT_CRITICAL(&kilit);
  prefs.begin("havya", false);
  if (prefs.getBool("a1", !a1) != a1)      prefs.putBool("a1", a1);
  if (prefs.getBool("a2", !a2) != a2)      prefs.putBool("a2", a2);
  if (prefs.getInt("h1", -1) != h1)        prefs.putInt("h1", h1);
  if (prefs.getInt("h2", -1) != h2)        prefs.putInt("h2", h2);
  if (prefs.getInt("sh", -1) != s)         prefs.putInt("sh", s);
  if (prefs.getInt("shfan", -1) != f)      prefs.putInt("shfan", f);
  if (prefs.getInt("emme", -1) != (int)m)  prefs.putInt("emme", (int)m);
  prefs.end();
}

void ayarlariKaydet()
{
  Kalibrasyon kal[2]; PidAyar p[3]; int h1, h2, s;
  portENTER_CRITICAL(&kilit);
  kal[0] = kKal[0]; kal[1] = kKal[1];
  p[0] = kPid[0]; p[1] = kPid[1]; p[2] = kPid[2];
  h1 = kHavya[0].hedef; h2 = kHavya[1].hedef; s = kShHedef;
  portEXIT_CRITICAL(&kilit);

  prefs.begin("havya", false);
  prefs.putBytes("kal0", &kal[0], sizeof(Kalibrasyon));
  prefs.putBytes("kal1", &kal[1], sizeof(Kalibrasyon));
  prefs.putBytes("pid3", p, sizeof(p));
  prefs.putInt("h1", h1);
  prefs.putInt("h2", h2);
  prefs.putInt("sh", s);
  prefs.end();
  hedefleriKaydet();   // emme modu da
}

// ---------------------------------------------------------------------
//  Baslatma
// ---------------------------------------------------------------------
void kontrolBaslat()
{
  // Once guvenli cikis durumlari: isiticilar kapali, SSR kapali, role birakik.
  // Kol fani acik baslar: sicak hava kolu sicak olabilir, olcum gelene kadar sogutsun.
  digitalWrite(PIN_HAVYA1, HIGH);   pinMode(PIN_HAVYA1, OUTPUT);   digitalWrite(PIN_HAVYA1, HIGH);
  digitalWrite(PIN_HAVYA2, HIGH);   pinMode(PIN_HAVYA2, OUTPUT);   digitalWrite(PIN_HAVYA2, HIGH);
  digitalWrite(PIN_SSR, LOW);       pinMode(PIN_SSR, OUTPUT);      digitalWrite(PIN_SSR, LOW);
  digitalWrite(PIN_EMME_ROLE, LOW); pinMode(PIN_EMME_ROLE, OUTPUT); digitalWrite(PIN_EMME_ROLE, LOW);
  digitalWrite(PIN_KOL_FAN, LOW);   pinMode(PIN_KOL_FAN, OUTPUT);  digitalWrite(PIN_KOL_FAN, LOW);

  // IO3/IO9/IO10 karttaki mikrofon yerine kablosuz modul soketine (bizim karta) baglansin
  pinMode(PIN_MIC_SECIM, OUTPUT);
  digitalWrite(PIN_MIC_SECIM, LOW);

  pinMode(PIN_REED, INPUT);                 // kartta 10k pull-up var
  pinMode(PIN_MAX_SCK, OUTPUT); digitalWrite(PIN_MAX_SCK, LOW);
  pinMode(PIN_MAX_CS,  OUTPUT); digitalWrite(PIN_MAX_CS,  HIGH);
  pinMode(PIN_MAX_SO,  INPUT_PULLUP);       // modul yoksa 0xFFFF okunur ve hata verir

  // Buzzer kanal 0, fan kanal 2: ayri zamanlayici kullanirlar. Ayni zamanlayicida
  // olsalardi her bip fanin PWM frekansini bozardi.
  ledcAttachChannel(PIN_BUZZER, 2700, 10, 0);
  ledcAttachChannel(PIN_KOL_FAN, SH_FAN_PWM_HZ, 10, 2);
  ledcWrite(PIN_KOL_FAN, 0);                // cikis LOW: fan tam hiz
  ledcWriteTone(PIN_BUZZER, 0);

  // I2C hatti ekran (gfx.init) tarafindan acilmis olmali: kontrolBaslat() ondan sonra cagrilir
  {
    uint8_t reg = 0x01, b[2];
    adsOk = lgfx::i2c::transactionWriteRead(I2C_PORT, ADS_ADRES, &reg, 1, b, 2).has_value();
  }

  ayarlariYukle();

  sh.fan = true;
  sh.fanBas = millis();
  sh.sogukBas = millis() - SH_SOGUMA_BEKLE_MS;   // soguk acilista fan hemen dursun

  for (int n = 0; n < 2; n++) {
    bHavya[n] = { HV_KAPALI, false, 0, 0, 0, 0, 0, false, "" };
  }
  bSh = { SH_KAPALI, false, 0, 0, false, kShHedef, 0, false, true, 100, "" };

  delay(300);   // MAX6675 ilk donusum

  esp_task_wdt_config_t wdt = { .timeout_ms = WDT_MS, .idle_core_mask = 0, .trigger_panic = true };
  if (esp_task_wdt_reconfigure(&wdt) != ESP_OK) esp_task_wdt_init(&wdt);

  xTaskCreatePinnedToCore(kontrolGorevi, "kontrol", 8192, nullptr, 10, nullptr, 0);
}

// ---------------------------------------------------------------------
//  Komutlar
// ---------------------------------------------------------------------
void havyaAyarla(int no, bool acik, int hedef)
{
  if (no < 1 || no > 2) return;
  portENTER_CRITICAL(&kilit);
  kHavya[no - 1].acik = acik;
  kHavya[no - 1].acilisUyku = false;                 // kullanici ayar yapti: normal calisma
  if (hedef > 0) kHavya[no - 1].hedef = constrain(hedef, HAVYA_MIN, HAVYA_MAX);   // 0: hedef degismez
  portEXIT_CRITICAL(&kilit);
}

void havyaAcilisUykusu(int no)
{
  if (no < 1 || no > 2) return;
  portENTER_CRITICAL(&kilit);
  kHavya[no - 1].acilisUyku = true;
  portEXIT_CRITICAL(&kilit);
}

void shAyarla(bool acik, int hedef)
{
  hedef = constrain(hedef, SH_MIN, SH_MAX);
  portENTER_CRITICAL(&kilit);
  kShAcik = acik;
  kShHedef = hedef;
  portEXIT_CRITICAL(&kilit);
}

void shFanAyarla(int yuzde)
{
  yuzde = constrain(yuzde, SH_FAN_MIN, SH_FAN_MAX);
  uint32_t t = millis(); if (t == 0) t = 1;
  portENTER_CRITICAL(&kilit);
  kShFan = yuzde;
  if (!kShAcik) kFanOnizle = t;             // isitici kapaliyken ayar: fan birkac saniye o hizda doner
  portEXIT_CRITICAL(&kilit);
}

void ritimModuAyarla(bool acik)
{
  kRitim = acik;
  prefs.putBool("ritim", acik);        // hemen kaydet: elektrik kesilse de kalsin
}

bool ritimModuAcik() { return kRitim; }

void gucSiniriAyarla(int yuzde)
{
  kGuc = constrain(yuzde, GUC_EN_AZ, GUC_EN_COK);
  prefs.putInt("guc", kGuc);
}

int gucSiniri() { return kGuc; }

int shFanOku()
{
  int f;
  portENTER_CRITICAL(&kilit); f = kShFan; portEXIT_CRITICAL(&kilit);
  return f;
}

void emmeAyarla(EmmeMod m)
{
  portENTER_CRITICAL(&kilit); kEmmeMod = m; portEXIT_CRITICAL(&kilit);
}

void hatalariSifirla()
{
  portENTER_CRITICAL(&kilit); kSifirla = true; portEXIT_CRITICAL(&kilit);
}

bool testBaslat(int kanal, int yuzde)
{
  if (kanal < 1 || kanal > 4) return false;
  yuzde = constrain(yuzde, 0, TEST_MAX_YUZDE);
  portENTER_CRITICAL(&kilit);
  bool ok = true;
  if (kanal <= 2 && kHavya[kanal - 1].acik) ok = false;   // once kanal kapatilmali
  if (kanal >= 3 && kShAcik) ok = false;
  if (ok) { kTestKanal = kanal; kTestYuzde = yuzde; kTestBas = millis(); }
  portEXIT_CRITICAL(&kilit);
  return ok;
}

void pidAyarla(int kanal, PidAyar p)
{
  if (kanal < 1 || kanal > 3) return;
  portENTER_CRITICAL(&kilit); kPid[kanal - 1] = p; portEXIT_CRITICAL(&kilit);
}

PidAyar pidOku(int kanal)
{
  PidAyar p = {false, 0, 0, 0};
  if (kanal < 1 || kanal > 3) return p;
  portENTER_CRITICAL(&kilit); p = kPid[kanal - 1]; portEXIT_CRITICAL(&kilit);
  return p;
}

// ---- kalibrasyon ----
static void duzYaz(int i, const Duzeltme &z)
{
  char ad[4] = { 'd', 'z', (char)('0' + i), 0 };
  prefs.begin("havya", false);
  prefs.putBytes(ad, &z, sizeof(z));
  prefs.end();
}

KalSonuc kalKaydet(int kanal, int nokta, float gercek)
{
  if (kanal < 1 || kanal > 3 || nokta < 0 || nokta >= KAL_NOKTA_SAYISI) return KAL_HAZIR_DEGIL;
  int i = kanal - 1;
  portENTER_CRITICAL(&kilit);
  float ham = (i < 2) ? bHavya[i].ham : bSh.ham;
  float sic = (i < 2) ? bHavya[i].sicaklik : bSh.sicaklik;
  bool calisiyor = (i < 2) ? (bHavya[i].durum == HV_HAZIR || bHavya[i].durum == HV_ISINIYOR)
                           : (bSh.durum == SH_HAZIR || bSh.durum == SH_ISINIYOR);
  bool dayandi = (i == 2) && (bSh.sinirda || bSh.yuzde >= 80);   // guc ya da kol siniri: hedefe cikamiyor
  Duzeltme z = kDuz[i];
  portEXIT_CRITICAL(&kilit);

  float uzak = fabsf(sic - KAL_NOKTA[nokta]);
  if (!calisiyor || uzak > (dayandi ? 90 : 12)) return KAL_HAZIR_DEGIL;
  if (fabsf(gercek - sic) > (i < 2 ? KAL_FARK_HAVYA : KAL_FARK_SH)) return KAL_FARK_BUYUK;
  z.n[nokta].var = true; z.n[nokta].ham = ham; z.n[nokta].gercek = gercek;
  if (!duzGecerli(i, z)) return KAL_TUTARSIZ;
  portENTER_CRITICAL(&kilit); kDuz[i] = z; portEXIT_CRITICAL(&kilit);
  duzYaz(i, z);
  return KAL_TAMAM;
}

KalNokta kalOku(int kanal, int nokta)
{
  KalNokta n = { false, 0, 0 };
  if (kanal < 1 || kanal > 3 || nokta < 0 || nokta >= KAL_NOKTA_SAYISI) return n;
  portENTER_CRITICAL(&kilit); n = kDuz[kanal - 1].n[nokta]; portEXIT_CRITICAL(&kilit);
  return n;
}

void kalSifirla(int kanal)
{
  if (kanal < 1 || kanal > 3) return;
  Duzeltme z = Duzeltme();
  portENTER_CRITICAL(&kilit);
  kDuz[kanal - 1] = z;
  if (kanal == 3) kPid[2] = SH_PID_FABRIKA;
  portEXIT_CRITICAL(&kilit);
  duzYaz(kanal - 1, z);
  if (kanal == 3) pidKaydet();
}

void shKalibrasyonModu(bool acik)
{
  portENTER_CRITICAL(&kilit); kShKalib = acik; portEXIT_CRITICAL(&kilit);
}

void otoPidBaslat()
{
  portENTER_CRITICAL(&kilit);
  kOtoBasla = true;
  bOto.durum = OTO_ISINIYOR; bOto.cevrim = 0; bOto.mesaj = "";
  portEXIT_CRITICAL(&kilit);
}

void otoPidDurdur()
{
  portENTER_CRITICAL(&kilit); kOtoBasla = false; kShAcik = false; portEXIT_CRITICAL(&kilit);
}

void otoPidSifirla()
{
  portENTER_CRITICAL(&kilit); if (bOto.durum >= OTO_BITTI) bOto.durum = OTO_YOK; portEXIT_CRITICAL(&kilit);
}

OtoBilgi otoPidBilgi()
{
  OtoBilgi b;
  portENTER_CRITICAL(&kilit); b = bOto; portEXIT_CRITICAL(&kilit);
  return b;
}

void pidKaydet()
{
  PidAyar p[3];
  portENTER_CRITICAL(&kilit); p[0] = kPid[0]; p[1] = kPid[1]; p[2] = kPid[2]; portEXIT_CRITICAL(&kilit);
  prefs.begin("havya", false);
  prefs.putBytes("pid3", p, sizeof(p));
  prefs.end();
}

// ---------------------------------------------------------------------
//  Bilgi
// ---------------------------------------------------------------------
HavyaBilgi havyaBilgi(int no)
{
  HavyaBilgi b;
  portENTER_CRITICAL(&kilit); b = bHavya[constrain(no, 1, 2) - 1]; portEXIT_CRITICAL(&kilit);
  return b;
}

ShBilgi shBilgi()
{
  ShBilgi b;
  portENTER_CRITICAL(&kilit); b = bSh; portEXIT_CRITICAL(&kilit);
  return b;
}

bool emmeAcikMi()
{
  bool e;
  portENTER_CRITICAL(&kilit); e = bEmme; portEXIT_CRITICAL(&kilit);
  return e;
}

EmmeMod emmeModu()
{
  EmmeMod m;
  portENTER_CRITICAL(&kilit); m = kEmmeMod; portEXIT_CRITICAL(&kilit);
  return m;
}

bool adsVarMi() { return adsOk; }

void ekranIsiBasla(int sureMs)
{
  for (int i = 0; i < 100 && kSonrakiOlcum; i++) {   // kontrol gorevi durursa arayuz takilmasin
    if (!kOlcumde && (int32_t)(kSonrakiOlcum - millis()) >= sureMs) break;
    delay(1);
  }
  kEkranMesgul = true;
}

void ekranIsiBitti() { kEkranMesgul = false; }

const char *havyaDurumAdi(HavyaDurum d)
{
  switch (d) {
    case HV_KAPALI:   return "KAPALI";
    case HV_ISINIYOR: return "ISINIYOR";
    case HV_HAZIR:    return "HAZIR";
    case HV_UYKU:     return "UYKU";
    case HV_UC_YOK:   return "UC YOK";
    case HV_HATA:     return "HATA";
    case HV_TEST:     return "TEST";
  }
  return "?";
}

const char *shDurumAdi(ShDurum d)
{
  switch (d) {
    case SH_KAPALI:       return "KAPALI";
    case SH_FAN_BASLIYOR: return "FAN BASLIYOR";
    case SH_ISINIYOR:     return "ISINIYOR";
    case SH_HAZIR:        return "HAZIR";
    case SH_SOGUYOR:      return "SOGUYOR";
    case SH_STANDDA:      return "STANDDA";
    case SH_HATA:         return "HATA";
    case SH_TEST:         return "TEST";
  }
  return "?";
}
