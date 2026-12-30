#pragma once
#include <stdint.h>

// Ekrandaki dikdortgen alan (dugme, kart)
struct Kutu { int x, y, w, h; };

// Havya durumuna gore cizilen ayi
enum Ayi : uint8_t { AYI_YOK, AYI_HALTER, AYI_KAYNAKCI, AYI_SOLUKLANAN, AYI_UYUKLAYAN, AYI_KIS_UYKUSU, AYI_OLU_TAKLIDI, AYI_GAZETE };

// Bir kanalin ekranda gosterilecek hali
struct KanalGor {
  bool acik;           // kullanici calistirmis mi
  float sicaklik;
  bool sicaklikVar;
  bool ucYok;          // uc takili degil (sadece havyalar)
  Ayi ayi;             // guc cubugunun yerinde hangi ayi (sadece havyalar)
  bool kisUykusu;      // standda cok uzun kaldi, isitma tamamen kesildi (sadece havyalar)
  int hedef;
  int yuzde;
  const char *durumYazi;
  uint16_t durumRenk;
  const char *hata;
};

// Ekran sayfalari
enum Sayfa { S_ANA, S_AYAR, S_GUC, S_GUNCELLE, S_WIFI, S_KLAVYE, S_KANAL, S_KAL_SEC, S_KAL_NOKTA, S_KAL_OLC, S_OTO };
