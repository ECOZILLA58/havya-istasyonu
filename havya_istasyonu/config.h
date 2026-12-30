#pragma once

// =====================================================================
//  Havya istasyonu - pinler ve sinirlar
//  CrowPanel Advance 2.8" V1.2 (ESP32-S3)
// =====================================================================

// ---------- Pinler ----------
#define PIN_HAVYA1      17   // HIGH = isitici KAPALI (BC337 + bootstrap surucu)
#define PIN_HAVYA2      10   // HIGH = isitici KAPALI
#define PIN_SSR         18   // HIGH = SSR acik (sicak hava isiticisi)
#define PIN_KOL_FAN      1   // LOW  = kol fani acik (transistor ters cevirir)
#define PIN_EMME_ROLE    9   // HIGH = role ceker (emme fani acik)
#define PIN_REED         3   // LOW  = sicak hava kolu standda
#define PIN_BUZZER       8
#define PIN_MAX_SO       2
#define PIN_MAX_SCK     43
#define PIN_MAX_CS      44
#define PIN_I2C_SDA     15
#define PIN_I2C_SCL     16
#define PIN_SD_MOSI      6   // kartin SD yuvasi (ekran koruyucu videosu)
#define PIN_SD_MISO      4
#define PIN_SD_SCK       5
#define PIN_SD_CS        7
#define PIN_MIC_SECIM   45   // LOW = IO3/IO9/IO10 kablosuz modul soketine (bizim karta) gider

#define I2C_PORT         0   // dokunmatikle ayni I2C portu (IO15/IO16)
#define ADS_ADRES     0x48
#define ADS_TC1          0
#define ADS_ANAHTAR1     1
#define ADS_TC2          2
#define ADS_ANAHTAR2     3

// ---------- Havyalar (T245 / C245) ----------
#define HAVYA_PENCERE_MS        50     // her 50 ms'de bir olcum + guc penceresi
#define HAVYA_OTURMA_US       5000     // isitici kapandiktan sonra olcume kadar bekleme (2. havya testi: 1000 -> 5000)
#define OLCUM_ATLA_EN_COK        2     // ekran cizimine denk gelen en fazla bu kadar okuma ust uste atlanir
#define HAVYA_MIN              150
#define HAVYA_MAX              450
#define HAVYA_VARSAYILAN       320
#define HAVYA_UYKU             150     // standdayken bu sicakliga iner
// Calisirken standa konunca bekleme (uc omru + cabuk hazir olma). Son 3 molanin suresine bakilir:
//   TEMPOLU   hepsi RITIM_KISA_SN'den kisa : RITIM_KISA_DUS kadar duser, en uzun molanin biraz ustu kadar bekler (20-60 sn)
//   KISA MOLA hepsi 1-3 dk ve birbirine yakin: RITIM_ORTA_SIC'e iner, en uzun molanin biraz ustu kadar bekler
//   SEYREK    hepsi RITIM_UZUN_SN'den uzun : dogrudan HAVYA_UYKU
//   belirsiz  (yeni basladi ya da duzensiz): INIS_ILK duser, 1 dk yavas iner, sonra hizlanir (350'den 150'ye ~1.8 dk)
// Bekleme bitince hepsi dakikada INIS_HIZLI derece ile HAVYA_UYKU'ya iner.
// 150'den calisma sicakligina donus ~7 sn surdugu icin sicakta uzun beklemenin faydasi az, uca zarari cok.
#define HAVYA_INIS_ILK          50     // C
#define HAVYA_INIS_YAVAS        60     // C/dk
#define HAVYA_INIS_YAVAS_DK      1
#define HAVYA_INIS_HIZLI       120     // C/dk
#define RITIM_KISA_SN           60
#define RITIM_KISA_DUS          50     // C
#define RITIM_KISA_BEKLE_EN_AZ  20     // sn
#define RITIM_KISA_BEKLE_EN_COK 60
#define RITIM_ORTA_EN_SN       180
#define RITIM_ORTA_SIC         200     // C
#define RITIM_UZUN_SN          180
#define RITIM_EN_AZ_SN           2     // bundan kisa stand temasi mola sayilmaz
#define RITIM_YOKLAMA_MS      3000     // bundan kisa kaldirma sayilmaz (yoklama, temas titremesi)
#define HAVYA_UYKU_KAPAT_DK     15     // standda bu kadar dakika kalirsa isitmayi keser
#define HAVYA_ASIRI            480     // bunun ustu kesin hata
#define HAVYA_UC_YOK_MV       3000     // opamp cikisi bunun ustundeyse uc takili degil
#define HAVYA_UC_YOK_KAPAT_MS 1000     // acik kanalda uc bu kadar sure takili degilse kanal kapanir
#define HAVYA_ACILISTA_DEVAM     2     // 2: enerji gelince havyalar hep calisir, 1: sadece kapanmadan once calisanlar, 0: hep KAPALI
#define OTOKAYIT_MS              3000  // hedef/emme degisince bu kadar sonra otomatik kaydet
#define HAVYA_HAZIR_BANT         5     // hedefe bu kadar yakinsa "HAZIR"
#define HAVYA_HAZIR_CIKIS        8     // HAZIR olduktan sonra ancak bu kadar uzaklasinca "ISINIYOR" yazar (yazi gidip gelmesin)
#define HAZIR_BIP_FARK          10     // standda hedeften bu kadar uzaklasinca, yeniden ulasinca tekrar bip (havya ve sicak hava)
#define HAVYA_ISINMA_KONTROL_MS 15000  // tam gucte bu surede...
#define HAVYA_ISINMA_MIN_ARTIS   15    // ...en az bu kadar isinmali, yoksa hata
// GUC SINIRI (%): AYARLAR > GUC sayfasindan degisir, kalicidir. C245 ~9A ceker;
// GUC_UYARI'nin ustu icin havya sigortalari 10A gecikmeli olmali (6A atar), ekran uyarir ve iki kez sorar.
#define GUC_VARSAYILAN          70
#define GUC_EN_AZ               40
#define GUC_EN_COK             100
#define GUC_ADIM                 5
#define GUC_UYARI               80
// Hedefe yaklasma: hedefin HAVYA_YAKIN derece altina kadar tam guc, sonra guc fark kadar azalir (P) ve
// hedefte tam gereken kadar verilir (I). Eskiden hedefte de tam guc darbesi veriliyordu, uc hep birkac derece fazla duruyordu.
#define HAVYA_YAKIN             20     // C
#define HAVYA_KP              6.0f     // % / C
#define HAVYA_KI              2.0f     // % / (C.sn)
#define HAVYA_TUTMA          0.02f     // % / C: baslangic tahmini, 350 C'de ~%6.5; gerisini I bulur
#define HAVYA_EN_AZ_DARBE        2     // ms; bundan kisa darbe biriktirilir
// Soguk isinma kontrolu (guc sinirindan bagimsiz): TC takili kalirsa ya da koparsa
// havya sinirsiz isinmasin. 150 C altinda, verilen enerji HAVYA_SOGUK_ENERJI'ye
// (yuzde x saniye; 300 = tam guc 3 sn, %40 sinirla 7.5 sn) ulastiginda sicaklik
// en az HAVYA_SOGUK_MIN_ARTIS kadar artmamissa HATA.
#define HAVYA_SOGUK_SINIR      150
#define HAVYA_SOGUK_ENERJI     300
#define HAVYA_SOGUK_MIN_ARTIS   30
#define HAVYA_KAPALI_ISINMA     30     // kanal kapaliyken bu kadar isinirsa donanim arizasi alarmi
#define HAVYALAR_CAKISMASIN      1     // 1: iki havya ayni anda tam guc cekmez (SMPS korumasi)
#define ANAHTAR_STANDDA_MV    1000     // anahtar girisi bunun altindaysa havya standda
#define ANAHTAR_OKUMA_PENCERE    4     // stand anahtarlari her 4 pencerede bir okunur

// ---------- Sicak hava (Baku kol, MAX6675) ----------
#define SH_PENCERE_MS          500     // SSR zaman orantili pencere
#define SH_OKUMA_MS            250     // MAX6675 en az 220 ms ister
#define SH_MIN                 100
#define SH_MAX                 450
#define SH_VARSAYILAN          300
#define SH_ASIRI               500
#define SH_FAN_ONCE_MS        3000     // isitici, fan bu kadar calistiktan sonra acilir
#define SH_SOGUMA               60     // kapaninca fan bu sicakligin altina kadar doner
#define SH_SOGUMA_BEKLE_MS    5000     // sicaklik bu kadar sure SH_SOGUMA altinda kalinca fan durur
#define SH_SOGUMA_TEKRAR       130     // fan durduktan sonra kolun ic isisi sicakligi biraz geri cikarir;
                                       // fan ancak bunun ustunde yeniden calisir
#define SH_FILTRE_N              3     // MAX6675 medyan filtresi (3 okuma = 0.75 sn; uzun filtre gecikme yapip salindiriyor)
#define SH_FILTRE_ALFA        0.5f     // medyandan sonra yumusatma (1 = filtre yok)
// Kol cok hizli: tam gucte ~90 C/sn isiniyor, sensor ~1 sn gec goruyor (29.12.2026 videosundan olculdu).
#define SH_YAKIN              40.0f    // C: hedefe bundan uzakken...
#define SH_HIZLI               4.0f    // C/sn: ...ve bundan hizli isinirken integral birikmez, tahmini tutma gucunde bekler
#define SH_TUTMA             0.029f    // % / C: tam fanda 350 C'yi tutmak ~%30 guc
#define SH_REED_MS             300     // stand (reed) bu kadar sabit kalinca kabul edilir
#define SH_ISINMA_KONTROL_MS 30000     // tam guc isteniyorken bu surede...
#define SH_ISINMA_MIN_ARTIS     20     // ...en az bu kadar isinmali, yoksa hata
#define SH_SOGUK_SINIR         150     // bu sicakligin altinda daha siki kontrol (sensor kopuk/takili kalmis olabilir)
#define SH_SOGUK_KONTROL_MS  12000
#define SH_DOYMA_SINIR         200     // bunun ustunde guc yetmeyip hedefe varamamak hata sayilmaz (yuksek hava)
#define SH_DONUK_MS          20000     // isitirken ham okuma bu kadar sure hic degismezse sensor donmus sayilir
#define SH_HAZIR_BANT            5

// ---------- Sicak hava fan hizi (kol fani, IO1 -> BC337 -> IRFZ44N) ----------
// Surucu: R19 4.7k gate cekme direnci, D12 1N5819 ters diyot var. 4.7k yuzunden MOSFET
// yaklasik 5 us gec acilir; SH_FAN_GECIKME_US bunu telafi eder.
#define SH_FAN_PWM_HZ        20000     // kulagin duymayacagi frekans
#define SH_FAN_GECIKME_US        5
#define SH_FAN_MIN              40     // %; fan bunun altinda durabilir, dusurme
#define SH_FAN_MAX             100
#define SH_FAN_VARSAYILAN      100
#define SH_FAN_ADIM              5
#define SH_FAN_KALKIS_MS      2000     // her kalkista bu kadar tam hiz, sonra ayarlanan hiz
#define SH_FAN_ONIZLE_MS      8000     // isitici kapaliyken fan ayari degisince bu kadar o hizda doner
#define SH_AZ_HAVA_FAN          60     // fan bunun altindaysa...
#define SH_AZ_HAVA_MAX         350     // ...sicaklik en fazla bu
#define SH_MIN_FAN_GUC          60     // fan SH_FAN_MIN'deyken isitici gucu en fazla bu (%), %100 fanda 100

// ---------- SSR DENEME MODU ----------
// 1: ilk deneme. Acilista sicak hava hedefi SH_MIN (100 C) olur, SSR gucu
//    SH_MAX_YUZDE ile sinirlanir, "isinmiyor" hatasi kapali (ampulle denerken
//    sensor isinmaz). Deneme bitince 0 yap.
#define SH_DENEME                0
#if SH_DENEME
  #define SH_MAX_YUZDE          25     // en fazla dortte bir guc
#else
  #define SH_MAX_YUZDE         100
#endif

// ---------- Kalibrasyon ----------
#define KAL_NOKTA_SAYISI         3
static const int KAL_NOKTA[KAL_NOKTA_SAYISI] = { 200, 300, 400 };
#define KAL_ODA                 25     // bu sicaklikta duzeltme sifir kabul edilir
#define KAL_FARK_HAVYA         100     // olculen ile gosterilen en fazla bu kadar farkli olabilir
#define KAL_FARK_SH            150
#define KAL_OTURMA_HAVYA_MS   8000     // hedefte bu kadar sabit kalinca "SIMDI OLC"
#define KAL_OTURMA_SH_MS     30000
#define KAL_SURE_MS         900000     // olcum ekrani 15 dk acik kalirsa isitma kapanir
#define SH_KAL_FAN              80     // sicak hava kalibrasyonu ve OTO PID bu fan hizinda yapilir
// Duzeltme sonrasi da gecerli DONANIM sinirlari (sensorun ham okumasi)
#define HAVYA_HAM_ASIRI        540
#define SH_HAM_SINIR           470     // isitici bolgesi bunun ustune cikarilmaz
#define SH_HAM_SINIR_AZ_HAVA   400     // fan SH_AZ_HAVA_FAN altindayken

// ---------- Sicak hava OTO PID ----------
#define OTO_HEDEF              250     // ham sicaklik
#define OTO_ASIRI              430     // gecerse iptal
#define OTO_HIST                 2
#define OTO_CEVRIM               4     // ilk salinim atilir, kalan 3'unun ortalamasi alinir
#define OTO_KP               0.40f     // salinimdan PID: Ku carpani (sakin ayar; Ziegler-Nichols 0.6 bu kolda salindiriyor)
#define OTO_TI               0.90f     // integral suresi / salinim suresi
#define OTO_TD               0.25f     // turev suresi / salinim suresi
#define OTO_SURE_MS         300000     // 5 dk'da bitmezse iptal

// ---------- Surum ve internetten guncelleme ----------
#define SURUM                   24     // her yayinda bir artar; kart ancak bundan buyuk surumu indirir
#define GUN_DEPO "ECOZILLA58/havya-istasyonu"   // GitHub deposu (kullanici/depo)
#define GUN_SAGLAM_MS        10000     // yeni yazilim bu kadar sorunsuz calisinca kalici sayilir

// ---------- Ekran koruyucu ----------
#define KORUYUCU_DK              5     // bu kadar dakika hicbir sey yapilmazsa yunus videosu baslar
#define KARANLIK_DK             10     // video bu kadar dakika oynadiktan sonra ekran tamamen kararir
#define YUNUS_DOSYA   "/yunus.mjpeg"   // SD kartin kok dizininde, 320x240 ham MJPEG
#define YUNUS_FPS               15
#define YUNUS_EN_BUYUK     6000000     // bayt (PSRAM 8 MB)
#define YUNUS_EN_COK_KARE     3000

// ---------- Emme fani ----------
#define EMME_GECIKME_MS      30000     // is bitince bu kadar daha calisir

// ---------- Test komutlari ----------
#define TEST_SURE_MS         10000
#define TEST_MAX_YUZDE          50

// ---------- Guvenlik ----------
#define WDT_MS                2000     // kontrol gorevi takilirsa kart yeniden baslar
#define I2C_HATA_SINIRI          3     // art arda bu kadar okuma hatasi = HATA
