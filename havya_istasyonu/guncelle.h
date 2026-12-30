#pragma once
// =====================================================================
//  Internetten guncelleme
//  Wi-Fi sadece GUNCELLE sayfasindayken acilir. Yeni yazilim GitHub'daki "yayin" dalindan iner,
//  SHA-256 ile dogrulanir ve bos yazilim yerine yazilir. Yeni yazilim acilmazsa kart eskisine doner.
//  Bu dosyadaki islevler beklemez; isler arka planda ayri gorevde yurur.
// =====================================================================
#include <stdint.h>

enum GunDurum : uint8_t {
  GUN_BOS,          // henuz bir sey yapilmadi
  GUN_TARIYOR,      // Wi-Fi aglari araniyor
  GUN_BAGLANIYOR,
  GUN_SORUYOR,      // surum bilgisi okunuyor
  GUN_GUNCEL,       // karttaki en yeni surum
  GUN_YENI_VAR,
  GUN_INDIRIYOR,
  GUN_BITTI,        // yazildi, kart yeniden baslayacak
  GUN_AG_SEC,       // kayitli ag yok ya da gorunmuyor
  GUN_HATA
};

struct GunBilgi {
  GunDurum durum;
  int  yuzde;          // indirme
  int  yeniSurum;
  char mesaj[64];      // hata aciklamasi
  char aciklama[64];   // yeni surumde ne degisti
  char ag[33];         // baglanilan ag
  bool bagli;          // Wi-Fi su an bagli
  int8_t guc;          // dBm (bagliyken)
};

struct GunAg { char ad[33]; int8_t guc; bool sifreli; bool kayitli; };   // guc: dBm

GunBilgi gunBilgi();
bool gunMesgul();                                  // arka planda is suruyor
void gunTara();                                    // aglari ara
int  gunAgSayisi();
GunAg gunAgOku(int i);                             // gucluden zayifa
void gunAgDene(const char *ad, const char *sifre); // baglan; olursa agi kaydet ve surumu sor
void gunAgSec(const char *ad);                     // kayitli aga baglan, surumu sor
void gunKontrol();                                 // kayitli aga baglan, surumu sor
void gunIndir();                                   // yeni surumu indir, yaz, yeniden baslat
bool gunKayitliAgVar();
void gunKapat();                                   // Wi-Fi'yi kapat (is surerken bir sey yapmaz)
void gunAcilisTamam();                             // yeni yazilim saglam calisiyor: eskisine donme
int  gunGeriDonulen();                             // acilamayip geri donulen surum, yoksa 0
