#pragma once
#include <Arduino.h>

enum HavyaDurum : uint8_t { HV_KAPALI, HV_ISINIYOR, HV_HAZIR, HV_UYKU, HV_UC_YOK, HV_HATA, HV_TEST };
enum ShDurum    : uint8_t { SH_KAPALI, SH_FAN_BASLIYOR, SH_ISINIYOR, SH_HAZIR, SH_SOGUYOR, SH_STANDDA, SH_HATA, SH_TEST };
enum EmmeMod    : uint8_t { EMME_OTO, EMME_ACIK, EMME_KAPALI };

struct Kalibrasyon { float mv[4]; float c[4]; };   // opamp cikisi (mV) -> sicaklik (C)
struct PidAyar     { bool pid; float kp, ki, kd; };

// Sicaklik duzeltmesi: her noktada sensorun gosterdigi (ham) ve olculen (gercek) deger
struct KalNokta  { bool var; float ham, gercek; };
struct Duzeltme  { KalNokta n[3]; };
enum KalSonuc : uint8_t { KAL_TAMAM, KAL_HAZIR_DEGIL, KAL_FARK_BUYUK, KAL_TUTARSIZ };

enum OtoDurum : uint8_t { OTO_YOK, OTO_ISINIYOR, OTO_OLCUYOR, OTO_BITTI, OTO_IPTAL };
struct OtoBilgi  { OtoDurum durum; int cevrim; PidAyar pid; const char *mesaj; };

struct HavyaBilgi {
  HavyaDurum durum;
  bool calisiyor;      // kullanici BASLAT demis mi (komut)
  float sicaklik;
  float mv;
  float ham;           // duzeltmesiz sicaklik (ortalamasi)
  int hedef;
  int yuzde;
  bool standda;
  const char *hata;
  uint8_t ritim;       // standda sicak bekliyorsa: 1 belirsiz, 2 tempolu, 3 kisa mola; 0: uykuda / standda degil
};

struct ShBilgi {
  ShDurum durum;
  bool calisiyor;      // kullanici BASLAT demis mi (komut)
  float sicaklik;
  float ham;           // duzeltmesiz sicaklik (ortalamasi)
  bool sinirda;        // kolun donanim sinirina dayandi, hedefe cikamaz
  int hedef;
  int yuzde;
  bool standda;
  bool fan;
  int fanHiz;          // o anda uygulanan fan hizi (%)
  const char *hata;
};

void kontrolBaslat();

// ---- komutlar (loop / arayuz tarafindan cagrilir) ----
void havyaAyarla(int no, bool acik, int hedef);   // no: 1 veya 2; hedef 0 ise degismez
void havyaAcilisUykusu(int no);                   // enerji gelince: standdan kaldirilana kadar uyku sicakligi
void shAyarla(bool acik, int hedef);
void shFanAyarla(int yuzde);                      // SH_FAN_MIN..SH_FAN_MAX
int  shFanOku();
void ritimModuAyarla(bool acik);                  // standda bekleme: true = ritmi ogrenir, false = hep ayni kademe. Kalici
bool ritimModuAcik();
void gucSiniriAyarla(int yuzde);                  // iki havyanin guc siniri (GUC_EN_AZ..GUC_EN_COK). Kalici
int  gucSiniri();
void ekranIsiBasla(int sureMs);                  // iki sicaklik olcumu arasinda sureMs bos zaman bekler
void ekranIsiBitti();
int  shHedefSiniri(int fanYuzde);                 // bu fan hizinda izin verilen en yuksek sicaklik
void emmeAyarla(EmmeMod m);
void hatalariSifirla();
bool testBaslat(int kanal, int yuzde);            // 1,2 havya; 3 sicak hava; 4 kol fani
void pidAyarla(int kanal, PidAyar p);             // 1,2 havya; 3 sicak hava
PidAyar pidOku(int kanal);
// ---- kalibrasyon (kanal: 1,2 havya; 3 sicak hava) ----
KalSonuc kalKaydet(int kanal, int nokta, float gercek);   // o anki ham okumayi gercek degerle esler, kaydeder
KalNokta kalOku(int kanal, int nokta);
void kalSifirla(int kanal);                               // fabrika ayari (sicak havada PID de)
void shKalibrasyonModu(bool acik);                        // fan SH_KAL_FAN'da sabit
void otoPidBaslat();
void otoPidDurdur();
void otoPidSifirla();                                     // ekran icin: durumu OTO_YOK yapar
OtoBilgi otoPidBilgi();
void pidKaydet();
void ayarlariKaydet();
void hedefleriOku(int &h1, int &h2, int &s);       // kayitli hedefler (acilis icin)
void hedefleriKaydet();
bool havyaAcilistaAcikti(int no);                 // enerji kesilmeden once havya calisiyor muydu

// ---- bilgi ----
HavyaBilgi havyaBilgi(int no);
ShBilgi shBilgi();
bool emmeAcikMi();
EmmeMod emmeModu();
bool adsVarMi();
const char *havyaDurumAdi(HavyaDurum d);
const char *shDurumAdi(ShDurum d);
void bipIste(int adet);                         // arayuzden kisa bip
