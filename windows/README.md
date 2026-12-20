# Windows uyumluluk önizlemesi

`CombatArms.exe` launcher ve `Server/cae-lobby.exe` Windows x64 için derlenir.
Oyunun 32 bit Windows istemcisi `MacPort/Client` içinden paketlenir. Son macOS
TAG/navigasyon/yakın dövüş, bot düzenleme, ekipman presetleri ve yükleme animasyonu
bu orijinal Windows oyun DLL'lerine henüz taşınmamıştır. Bu paket özellik eşdeğeri
bir Windows portu olarak sunulmaz.

Windows 10/11 x64'te ZIP'i bütünüyle yazılabilir bir dizine çıkarıp CombatArms.exe'yi
çalıştırın. Kullanıcı/şifre `admin/admin`. Kayıtlar `Saves/` içindedir. Launcher
kendisine ait sunucuyu başlatır, oyuna localhost adresini verir ve oyun bitince
kendi süreç grubunu kapatır. Dolu portları kullanan başka sunucuları kapatmaz.

## Derleme

[Resmî LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw/releases) macOS toolchain'i
ile (bu paket: 20261020, UCRT):

```sh
LLVM_MINGW=/absolute/path/to/llvm-mingw sh windows/build.sh
python3 windows/package.py --out /absolute/new/output/directory
```

Çıktı: ZIP ve açılmış portable klasör. Paketleme özgün Source ağacını değiştirmez;
kişisel profilleri, kayıtları ve günlükleri paketten çıkarır. `manifest.json`
çalıştırılabilir dosyaların SHA256 özetlerini içerir. Python yalnız derleme/paketleme
makinesinde gerekir, Windows oyuncusunda gerekmez.

## Doğrulama

- Mac lobi testlerinin tamamı geçti (`make -C MacPort/cae-lobby test`).
- Gerçek Windows PE sunucu, izole Wine 11.18 prefix'inde çalıştırıldı. Mevcut
  `test_accept.py` ve `test_shop.py` geçti: giriş, karakter oluşturma, Türkçe sohbet,
  market, satın alma, kasa, ekipman ve yeniden başlatmada kayıt.
- Wine Winsock dinleyicilerini wineserver tuttuğu için bu koşuda test sürücüsünün
  yalnız `is_listening` kontrolü PID filtresi olmadan özel test portuna baktı;
  protokol beklentileri değiştirilmedi.
- Launcher, ayrı bir test dizininde sahte oyun süreciyle çalıştırıldı: sunucunun
  hazır olmasını bekleme, oyun çalışma dizini/localhost argümanları, çıkışta
  sunucunun kapanması geçti. Gerçek oyunun Windows grafik/maç testi yapılmadı.
- ZIP'teki 811 dosyanın CRC kontrolü geçti.
