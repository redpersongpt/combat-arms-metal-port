# Combat Arms native macOS istemcisi: 1:1 hedefi için önceliklendirilmiş mühendislik planı

Bu plan salt okunur bir incelemeyle hazırlandı (2026-10-05, saat 22:45 civarı). Gap haritası, eleştirmen düzeltmeleri ve onaylanmış renderer bulguları tekilleştirildi; her madde mevcut ağaçla yeniden doğrulandı. Yollar `native/` köküne göredir. `SRC` = `Source/src/CombatArms_UC/CombatArms`.

## Mevcut durum

- **Derlenenler.** Motor (`ENGINE_RENDERER=d3d`), 985 çeviri birimi, `build/game/{CShell,Object,ClientFx}.dylib` (22:35) ve `build/bin/CombatArms` derleniyor ve bağlanıyor.
- **Son native koşu.** `build/client-console.log` (22:15) şu satırla bitiyor: `Error in Attributes\Weapons.txt: cannot load ammo Colt_1911A1_MEU`. Ardından `build/client-cshell.log` içinde `exit 139` var. Sebep `SAFE_STRCPY` (B1).
  - Düzeltme `patches/ENGINE/sdk/inc/ltbasedefs.h.patch` içinde (`std::is_array` testi). Commit edilmemiş, 22:29'da stage edilmiş, dylib'ler 22:35'te yeniden derlenmiş. Koşuyla doğrulanmadı.
- **Hâlâ geçerli olduğunu doğruladıklarım:**
  - `client_app` `PostInitializeResources`'ı çağırmıyor; yalnız `ca_engine_headless.cpp:502` çağırıyor.
  - `SetWSInstance`, `SIGPIPE`, `RLIMIT`, `LocaleManager` ve `URLDownloaderFactory` ağaçta yok.
  - `UIControl.cpp` `SeekDefault*` yamasız (`build/src-utf8/LIBS/UiLib/UIControl/UIControl.cpp:1615-1643`).
  - `LTCOMPAT_RETAIL_DATA` yalnız 3 dosyayı kapsıyor: GameButeMgr, StringListButeMgr, LanguageListButeMgr.
- **Haritadan bayat olduğu için çıkarılanlar:**
  - Object.dylib bağlanmıyor / 11 ObjShared TU derlenmiyor.
  - GUIEditCtrl, UIControl, UIListControl ve ItemCategoryMGR derleme hataları.
  - HookWindow LP64 sorunu (yamalı).
  - "CShell D3D9MDevice sembolleri ikinci kopya": `mk/game.mk` `-Wl,-U` kullanıyor, tek kopya var.
- **Ek gözlem.** `client-console.log` içinde `CD3D_Shell::BuildDeviceList m_pD3D->CheckDeviceType false` satırı var. Zararsız olduğu doğrulanmadı (WP-RENDER görevi).

---

## 0. Temel kararlar

| # | Karar | Gerekçe |
|---|---|---|
| **K1** | **Motor ve oyun Final_BR semantiğiyle derlenir:** `-D_FINAL -D__FINAL`. Final_BR.vsprops'taki `_ENABLE_XIGNCODE`, `CHECK_MODULE_INTEGRITY` ve `ENABLE_SECURE_*` bilinçli olarak dışarıda kalır; `NOT_CHECK_MODULE_INTEGRITY` ve `DISABLE_SECURE_*` korunur. Geliştirme için `CA_CONFIG=release` seçeneği kalır (o modda `LTCOMPAT_RETAIL_DATA` sürer). | Dağıtılan Engine.exe ve CShell Final_BR derlemesi: pdb yolu `Win32-Final_BR`, şifreli XML/attribute/profil/Game\Etc dosyaları, Final dosya adları (`C_P.txt`, `CartList.txt`). Tek bayrak şunları birlikte kapatır: ProfileMgr Blowfish anahtarı, 5 XML yükleyici + ItemCategory + Game\Etc anahtar ve adları, `szConfigLines` (130 `AddAction`, `enabledevice`, varsayılan bağlamalar), Final konsol davranışı, `GenerateHash`, `IsBlockCommand`, `!_FINAL` hata ayıklama yolları (bıçak duraklatma zamanlayıcısı, `Test*.txt` yazımı, LAN ekranları, ServerSelect konsol ezmeleri). ABI riski düşük: `ENGINE/sdk/inc` içinde `_FINAL` yalnız `ltbasedefs.h` satır içi kodunda geçiyor. Yedek plan: `LTCOMPAT_RETAIL_DATA` 13 siteye genişletilir ve `szConfigLines`'tan otomatik `autoexec.cfg` üretilir. |
| **K2** | Nexon messenger: **"offline başarılı init"**. `Init` başarılı döner, diğer her çağrı temiz biçimde başarısız olur. NATIVE_PORT.md karar 6 düzeltilir. | Şu anki "her çağrı başarısız" davranışı ölümcül: `NM_INIT_FAILED` → `ShutDownWithMessage`. |
| **K3** | HWID/WinLicense: Release_BR'nin `DISABLE_SECURE_LIB_LINK` dalı bayt bayt üretilir. Filigran `0xFF2F3A99` + `"00000000-0000-…"`, `Crypt`/`Decrypt` no-op. | `LogInAuthSvr` filigran olmadan `CA_NAUTH` göndermiyor. |
| **K4** | Auth uç noktası öncelik sırası (Engine.exe gibi): varsayılan → komut satırı → `CombatArms.cfg [Connection]`, yani cfg kazanır. Native başlatıcı cae-lobby'yi `--auth-port 10002` ile başlatır. | `MacPort/app/launcher.sh` de `AUTH_PORT=10002` kullanıyor; cfg ile tutarlı. |
| **K5** | Bink: `.bik` dosyaları çalışma zamanında native Bink 1 çözücüsüyle (`engine/sys/mac/bink_shim/bink_decoder.cpp`: tüm blok türleri, Bink audio DCT/RDFT; tablolar oyunun `binkw32.dll`'inden `gen_bink_tables.py` ile) doğrudan oynatılır, dönüşüm adımı yok. `binkvideomgrimpl.cpp` değişmeden native `binkw32` shim'i üzerinde derlenir. Bink 1 dosyası yoksa eski yol (`package/transcode_movies.sh` ile `.mov`, AVFoundation) yedek olarak kalır. | Uygulamada LGPL kod yok; çizim kodu orijinal kalır; 24 filmin 4668 karesi FFmpeg 8.1 ile bit bit aynı (`make bink-test`, e2e `m6`). |
| **K6** | Veri düzeni: salt okunur imzalı bundle. Çalışma dizini `~/Library/Application Support/Combat Arms/`; içinde bundle'a sembolik bağlar ve yazılabilir `Game/Etc`, `Profiles`, `Log`, `Jukebox`, `Screenshots` bulunur. | Tüm orijinal göreli yollar oyun koduna dokunmadan çalışır. |
| **K7** | Kayan nokta: `-ffp-contract=off`. x87'nin 24-bit hassasiyeti taklit edilmez (belgelenir). | MSVC'ye en yakın işlem başına yuvarlama. |
| **K8** | `WM_CHAR` UTF-16 kalır (CP1252'nin üst kümesi); sapma belgelenir. Tel üzerindeki dar dizgeler için CP_ACP=1252 kararı çok oyunculu DServer işine ertelenir. | Fireteam yalnız yerel sunucu kullanıyor. |

---

## 1. Blocker listesi (yol sırasıyla)

Sütunlar: belirti, kök neden, düzeltme ve sahip iş paketi (WP). "maj" ile işaretlenenler kesin blocker değil, ama 1:1 yolunda zorunlu.

### Boot (motor açılışından ilk CShell karesine ve giriş ekranına)

| ID | Belirti | Kök neden | Düzeltme | WP |
|---|---|---|---|---|
| **B1** | `cannot load ammo Colt_1911A1_MEU`, exit 139 | `SAFE_STRCPY` (`ltbasedefs.h:127-136`) dizi/işaretçi ayrımını `sizeof(dest)>4` ile yapıyor. LP64'te her `char*` hedef 7 karaktere kesiliyor. Etkilenenler: `GetNewString` (93 çağrı), `CButeListReader::CopyList` (83), `GetConsoleString`, ModelButeReader/Mgr. | Tip tabanlı yama (çalışma ağacında). Tam yeniden derleme, koşuyla doğrulama, `LTStrCpy`/`LTSNPrintF` sarmalayıcılarında başka `sizeof(pointer)` sezgisi taraması. | WP-0 → WP-FINAL |
| **B2** | B1'den sonraki init adımında (`CClientFXDB::Init`) yığın bozulması | `ReadTextFile`, `sscanf("%s %lu")` ile `uint32` hedeflere 8 bayt yazıyor (ClientFXDB.cpp:498-758). Metin `.fxf` CLIENTFX.rez içinde, ofset 82449. Sunucuda da ServerSpecialFX.cpp:664-707. | compat MSVC scanf sarmalayıcıları (integer dönüşümlerde `l` 32-bit) | WP-CRT |
| **B3** | `CProfileMgr::Init` başarısız → `ShutdownWithMessage` | ButeMgr `std::ifstream/ofstream` ters bölülü yolları çevirmiyor (`"Profiles\\player.txt"`, `Game\\ETC\\…`). `Player.txt`/`player.txt` büyük-küçük harf farkı da var. | ButeMgr yaması + `ltc_resolve_path`. **K1 ile birlikte etkinleşmeli** (bkz. Risk 2). | WP-DATA (+WP-CRT) |
| **B4** | Profil, XML ekranları ve Game\Etc yöneticileri şifreli veriyi çözemiyor | Anahtarlar ve Final dosya adları `_FINAL` altında: ProfileMgr.cpp:54-58, XMLLoader, XMLBaseScreen, XMLPopup, XMLToolTip, HUDXMLBase, ItemCategoryMGR, ServerItemPrice, CartList, BGMUserProfile, CustomOpenSlot, CustomCondition, QuickJoin. | K1 | WP-FINAL |
| **B5** | Ana döngü dönüyor ama ekran yok; auth bağlantısı hiç başlamıyor | `_WINDOW_MODE`'da `OnRenderInit`/`SwitchToScreen(SCREEN_ID_MAIN)` yalnız `PostInitializeResources` içinde; onu yalnız host çağırır (client.cpp:1568) | client.cpp:1452-1587 sırası | WP-HOST |
| **B6** | İlk XML kontrolünde SIGSEGV | `CUIControl::SeekDefaultGamePath/DirPath`, `'\\'` arıyor; compat `GetModuleFileName` `/` döndürüyor. `nLen<0` olunca `strncpy` taşıyor. | `LTCOMPAT_GAME` altında no-op (cwd zaten oyun kökü) | WP-DATA |

### Login

| ID | Belirti | Kök neden | Düzeltme | WP |
|---|---|---|---|---|
| **B7** | CRC onayından hemen sonra messenger hatasıyla kapanış | `_NM_DYNAMIC_LOAD`: nmconew yok → `InitNMCO` FALSE → `NM_INIT_FAILED` (senkron `SendMessage`) ve `AuthCRCAck` `ShutDownWithMessage` | K2 yaması | WP-NET |
| **B8** | Login'e basınca hiçbir şey gönderilmiyor | `m_pkWSInstance` NULL: `SetWSInstance` çağrısı yok, `CA_WinlicenseSDK.cpp` derlenmiyor | Native `CWSInterfaceImpl` (K3). `StartClient` sonrası `SetXignCodeInstance(NULL)` ve `SetWSInstance(...)`. | WP-IFACE + WP-HOST |
| **B9** | Argümansız (Finder) açılışta auth'a bağlanılamıyor → `ScreenXMLMain` kapanışı | `CA_CmdLineArgs` ve `CombatArms.cfg` ezmesi yok; `Ver` = `""` | `CA_CmdLineArgs::Parse` + `OverrideAuthIP/Port` + `StartClient` önceliği, birebir | WP-HOST |
| **B10** (maj) | Her lobby paketinde AppKit ana iş parçacığı ihlali (yarış veya çökme) | `user32_mac Post()` ağ iş parçacığından `[NSEvent mouseLocation]`/`NSScreen` çağırıyor | Önbelleğe alınmış atomik imleç konumu | WP-INPUT |
| **B11** | Başarılı NAuth veya karakter oluşturma sonrası SIGSEGV | `CA_IURLDownloaderFactory` kayıtlı değil. URLInfoMgr.cpp:82 NULL'ı dereference ediyor; `InGameBannerURL` boş değil. | Factory kaydı; `CreateURLDownloader` → `CA_CreateURLDownloader` (NULL) | WP-IFACE |

### Lobby

| ID | Belirti | Kök neden | Düzeltme | WP |
|---|---|---|---|---|
| **B12** (maj) | Lobby bağlantısı koparsa süreç ölüyor (SIGPIPE, exit 141) | `send()`; `SO_NOSIGPIPE` ya da `SIG_IGN` yok | Host'ta `SIG_IGN` + compat'ta `SO_NOSIGPIPE` | WP-HOST + WP-NET |
| **B13** | Yardım metni (BaseScreen:1819/2461), oyuncu katıldı/öldü mesajı (CBAClientInfoMgr:1103/1513/2122) ve çıkışta (InterfaceMgr:719) SIGSEGV | `ILocaleManager` hiç kaydedilmiyor (international_features hariç) | `LocaleManager` birebir: CHT/950, `IsNT`, `KeyboardLayout` | WP-IFACE |
| **B14** | Oda oluşturma popup'ı açılırken mod etiketi bozuk veya taşıyor | XMLCreateRoomPopup.cpp:1352-1362 `std::wostringstream` → libc++'nın 4 baytlık wchar kodu. CShell 27 libc++ geniş stream sembolü içe alıyor. | `std::wstring` birleştirme (+ ServerTime.cpp) | WP-GAMEFIX |
| **B15** (maj) | Oda listesi ve bekleme odasında `^0xAARRGGBB^` renk kodları şeffaf/yanlış | `swscanf` libSystem'in 4 baytlık sürümü (UITextControl.cpp:983/1040, GUITextCtrl.cpp:143) | 16-bit `swscanf`/`vswscanf` | WP-CRT |
| **B16** (maj) | Oyuncu adlarında yalnız ilk harf görünüyor | `FormatMessageW` geniş eklemeleri `char*` olarak basıyor | UTF-16 üzerinde native `FormatMessageW` | WP-CRT |

### Oda (bekleme odası ve başlatma)

| ID | Belirti | Kök neden | Düzeltme | WP |
|---|---|---|---|---|
| **B17** (maj) | Oda adı veya şifre değişince çökme | `fix_casts` kind (b): `(uint32)(intptr_t)pData` (staged ScreenXMLWaitingRoom.cpp:192/208); EquipListCtrl:1164, ModStatusCtrl:956 | kind (c) önceliği → `(uintptr_t)` | WP-GAMEFIX |
| **B18** (min) | `CLR_RoomCreate` gövdesi 24 bayt (beklenen 816) → başlatılmamış bellek okunuyor | cae-lobby struct kayması | Tam gövde | WP-EMU |

### Cabin Fever yükleme

| ID | Belirti | Kök neden | Düzeltme | WP |
|---|---|---|---|---|
| **B19** | Kapılar, WorldProperties (sis, gökyüzü), StartupCommand ve AINodeGuard yok | `LINKTO_MODULE`'deki `static int*` değişkenini clang atıyor → 57 sınıf TU'su arşivden çekilmiyor (`nm` ile doğrulandı) | `__attribute__((used))` | WP-SERVER |
| **B20** | Dünya geometrisi yok, dev bellek ayırma ya da çökme | d3d_renderblock.cpp:676 `size_t nIndex` 8 bayt okuyor; dosyada 4 bayt | `uint32` okuma | WP-RENDER |
| **B21** (maj) | Finder'dan açılışta yerel sunucu bazı .rez dosyalarını sessizce atlıyor | 105 + 105 ağaç ≈ 208 açık `FILE*`; GUI uygulaması soft limiti 256 | `setrlimit(RLIMIT_NOFILE)` | WP-HOST |
| **B22** (kapı) | In-process sunucu yolu native'de hiç çalışmadı | — | `ca_server_test` kapısı | WP-SERVER |

### Oynanış

| ID | Belirti | Kök neden | Düzeltme | WP |
|---|---|---|---|---|
| **B23** | Hareket ve ateş eylemi yok; klavye ve fare aygıtları kapalı | Final motor `szConfigLines` çalıştırır; native Release yalnız 4 satırlık `autoexec.cfg` okuyor | K1 | WP-FINAL |
| **B24** (maj) | Geç gelen `MID_PI_UPDATE` oyuncuları güncellenmiyor; nakit ve davet zamanlayıcıları çalışmıyor | `SetTimer` stub | Backend zamanlayıcıları (`WM_TIMER`) | WP-INPUT |
| **B25** (maj) | AI baş ve nişan dönüş hızı farklı | `clock()` macOS'ta CPU zamanı ölçüyor | Duvar saati `clock()` | WP-CRT |
| **B26** (maj) | Nişan hissi farklı (ivmeli) | NSEvent `deltaX` ivme eğrisinden geçmiş | Ham HID deltası | WP-INPUT |
| **B27** (maj) | Cabin Fever bitiş sinematikleri yok (15 s HUD'suz dünya) | `CreateVideoMgr` → NULL | K5 | WP-MEDIA |
| **B28** (maj) | İkinci maçta eski modül durumu kullanılıyor | Object.dylib TLV yüzünden `dlclose` edilemiyor | `pthread_key` + geçici kopya yedeği | WP-CRT + WP-SERVER |
| **B29** (min) | Sonuç ekranında ödül alanları 0 | `CL_SINGLE_PLAY_END` yanıtı çıplak 8 bayt | Tam yanıt | WP-EMU |
| **B30** (min) | Çıkışta çökme riski | AsyncProc iş parçacıkları `dlclose`'dan sonra da dönüyor | `ClearTCPConnections` içinde `Stop()` | WP-NET |

---

## 2. Paralel iş paketleri

### 2.0 Çalışma kuralları (çakışmasız paralellik için)

1. **Dosya sahipliği tektir.** Bir dosyayı ve bir `patches/<yol>.patch` dosyasını yalnız sahibi WP değiştirir. Başka bir WP orada değişiklik isterse sahibine görev bırakır.
2. **Yama akışı.** Her iş paketi yalnız kendi dosyası için `mk/mkpatch.sh <YOL>` çalıştırır. **`mk/mkpatch.sh --all` yasaktır**: başkalarının yarım düzenlemelerini de yakalar.
3. **Derleme dizini.** Her iş paketi ayrı bir derleme dizini kullanır (`make BUILD=build/wp-<ad>`; `mk/config.mk` `BUILD := build` olduğu için ezilebilir, WP-0 doğrular). İkinci seçenek ayrı bir `git worktree`; depo yaklaşık 201 MB. Testlerde `CA_GAME_DIR` bir **APFS klonunu** gösterir (`cp -cR MacPort/Client …/scratch/Client`). Final yazımları gerçek profili değiştirmesin.
4. **Arama.** `grep` burada ugrep sarmalayıcısı (`-I --ignore-files`): `native/build` ve CP949 kaynakları atlanır. "Bulunamadı" iddiaları `command grep -a -r` ile doğrulanır.
5. **Dokümanlar.** `README.md`, `NATIVE_PORT.md` ve `mk/` (aşağıdaki istisnalar hariç) tek sahiplidir. WP'ler README notlarını raporlarında verir, koordinatör birleştirir.

### 2.1 WP-0: Hazırlık ve sahiplik ayrımı (seri, ilk iş)

**Sahiplik (geçici):** `patches/ENGINE/sdk/inc/ltbasedefs.h.patch`, `mk/config.mk`, `mk/rules.mk` (çalışma ağacındaki değişiklikler), `mk/libs.mk`, `mk/tests.mk`, `mk/engine.mk` (yalnız hedef iskeletleri), `README.md`.

**İşler:**

1. Çalışma ağacındaki 3 değişikliği doğrulayıp commit et (`SAFE_STRCPY`, `-MD`, `.PRECIOUS`). Sonra `make clean && make -j8 && make game && make ENGINE_RENDERER=d3d client`.
2. Saf taşımalar (davranış değişmez):
   - `compat/win32_shell.h` içindeki `SetTimer`/`KillTimer`/`*Clipboard*` → `compat/win32_user.h` (WP-INPUT'a geçer).
   - `compat/win32_shell.cpp` içindeki `FormatMessageW` → `compat/wcrt16.cpp` (WP-CRT'ye geçer).
3. Sözleşme iskeletleri:
   - `compat/hostpath.h/.cpp`: `int ltc_resolve_path(const char* in, char* out, size_t n, int forWrite)`; ilk sürüm yalnız `\` → `/`. `ltcompat_SRCS`'e eklenir.
   - `engine/sys/mac/ltmac_hooks.h` + `engine/sys/mac/ltmac_hooks_default.cpp` (weak varsayılanlar):
     ```c++
     CWSInterface* ltmac_GetWSInterface();                       // WP-IFACE (varsayılan NULL)
     void ltmac_LocaleKeyboardLayout(uintptr_t hkl);             // WP-IFACE
     const char* ltmac_PrepareDataRoot(int argc, char** argv);   // WP-DATA (varsayılan: bugünkü GameDirectory)
     void ltmac_ShowAlert(const char* title, const char* text);  // WP-HOST (varsayılan: stderr)
     void* ltmac_PoolPush(void); void ltmac_PoolPop(void*);      // WP-HOST
     ```
4. Boş test hedefleri:
   - `tests/test_msvc_crt.cpp` (WP-CRT) ve `tests/test_gdi_text.cpp` (WP-TEXT) → `make test`.
   - `engine/tools/ca_server_test.cpp` → `make ENGINE_RENDERER=d3d server-test` (WP-SERVER).
   - `make ENGINE_RENDERER=d3d world-test` → `ca_engine_window --world` (WP-RENDER).
   - `make e2e M=<1..5>` → `tests/autotest/m<N>.txt` (WP-HOST'un `-autotest`'i gelene kadar `-quitafter` + log grep).
5. `make BUILD=…` ile ayrı derleme dizinlerinin çalıştığını doğrula; sabit `build/` kullanan yerleri düzelt.
6. README'ye sahiplik tablosunu ve bu planın kurallarını ekle. "Sıradaki iş veri ayrıştırma farkı" notunu `SAFE_STRCPY` olarak düzelt.

**Kabul:**

- `make test`, `make engine-test`, `make ENGINE_RENDERER=d3d client-test input-test` yeşil.
- Yeni hedefler boş haliyle geçiyor.
- Native koşu logunda `cannot load ammo` yok. Bir sonraki duruş noktası kaydedildi (beklenen B2 ya da B3).

### 2.2 WP-FINAL: Final_BR yapılandırması ve derleme sistemi


**Sahiplik:**
- `mk/*.mk` (`mk/sound.mk` hariç), `mk/stage.sh`, `mk/mkpatch.sh`, `mk/vcproj2mk.py`
- `compat/ltsdk_platform.h`, `compat/msvc_ver.h`
- `patches/ENGINE/sdk/inc/ltbasedefs.h.patch`
- `engine/sys/mac/counter.cpp`
- `engine/tools/ca_engine_headless.cpp`
- `game/parsexml/`
- `_FINAL` denetiminin gerektirdiği, başka WP'ye ait olmayan oyun ve motor yamaları. Liste, denetimin ilk günü yayımlanır.

**İşler:**

1. `CA_CONFIG ?= final` → `RELEASE_BR_DEFS += -D_FINAL -D__FINAL` (K1).
2. `_FINAL` denetimi: 26 `ENGINE/runtime` + 1 sdk + 173 GAME + 2 LIBS dosyası (`command grep -rlaE '^\s*#\s*(if|ifdef|ifndef|elif).*_FINAL'`). Final dallarındaki Windows'a özgü çağrılar listelenir ve derleme hataları giderilir. Bilinenler:
   - `__noop` (gamemath.h:62) → `ltsdk_platform.h`
   - counter.h Final `Counter` sınıfı ↔ native counter.cpp
   - d3d_device.cpp:945 (Final FILLMODE)
   - concommand.cpp `szConfigLines`
   - client.cpp Final yolları (native port WP-HOST'ta)
3. ABI denetimi: `IClientShell`, `ILTClient` ve `IServerShell` vtable düzeni iki yapılandırmada aynı olmalı. `-Xclang -fdump-vtable-layouts` farkı boş.
4. `engine-test`: `autoexec` denetimi yerine `actions` (≥130 eylem; `Forward`=0, `Fire`=8) ve `devices` (`##keyboard`, `##mouse` etkin). Görüntü ayarı `Profiles/player.txt` `[Display]`'den gelir.
5. Bayraklar:
   - `-ffp-contract=off` (K7).
   - `-Wsizeof-pointer-memaccess -Wsizeof-array-argument`: önce uyarı; WP-GAMEFIX bitince `-Werror`.
   - `-Wshorten-64-to-32` yalnız rapor olarak.
6. Parsexml modülü ve stub'ı kaldırılır. nm denetimi: CShell `::LoadScreenXml::LoadFile(TiXmlDocument*,CUIControl*)` tanımlıyor ve hiç `Parsexml::` sembolü yok.
7. `make test`'e eklenir: CShell, Object ve ClientFx'te libc++ geniş stream sembolleri (`IwNS_11char_traitsIwEE` içeren `basic_*stream`/`streambuf`) bulunmamalı. Önce uyarı; WP-GAMEFIX B14 bitince hata.
8. İsteğe bağlı: WP-MEDIA istediğinde `videomgr.cpp` ve `binkvideomgrimpl.cpp` d3d kaynak listesine alınır.

**Kabul:**

- `CA_CONFIG=final` ile temiz tam derleme sıfır hata verir. `make test` ve `make engine-test` (actions/devices dahil) yeşil.
- `strings build/game/CShell.dylib | grep -c Test_CartList` = 0.
- Klon veri dizininde 600 karelik koşudan sonra `find "$CA_GAME_DIR" -name '*\\*'` boş (ters bölülü ad yazılmıyor).
- Profil ve XML çözülüyor (WP-DATA B3/B6 ile birlikte): logda `Failed to init UISystem` ve `CProfileMgr::Init` hatası yok.
- `SAFE_STRCPY` birim testi (`char[8]`, `char[64]`, `char*`, `ptr+off`) geçiyor.

### 2.3 WP-HOST: Native istemci ana programı


**Sahiplik:**
- `engine/sys/mac/app/client_app.cpp/.h`
- `engine/tools/combatarms_main.cpp`
- yeni `engine/sys/mac/app/host_cmdline.cpp`, `host_instance.cpp`, `host_autotest.cpp`
- yeni `engine/sys/mac/host_mac.mm` (`NSAlert`, App Nap, autorelease pool yardımcıları)
- `tests/autotest/host/`

**İşler (öncelik sırası):**

1. **B5, B8:** `StartClient` → `SetXignCodeInstance(NULL)` + `SetWSInstance(ltmac_GetWSInterface())` → `InitializeResources` → `PostInitializeResources` → `RenderSplash(1)` 500 ms solma → `m_bProcessWindowMessages=TRUE` (client.cpp:1452-1587). Başlık yorumu `_WINDOW_MODE`'u anlatacak şekilde düzeltilir.
2. **B9:** `CA_CmdLineArgs` birebir:
   - Desteklenen biçimler: `--npp`/`-passport`, `--nxapp`, `--lc`, `--cc`, `--authip`/`-authip`, `--authport` (`=değer` biçimleri dahil), `--windowed`.
   - Varsayılan `26.78.14.104:10002`; ardından `<oyun dizini>/CombatArms.cfg` ezmesi (K4).
   - `Ver` varsayılanı `COMBAT_CLIENT_VERSION_NARROW`; `SetLanguageCode2CC(--lc)`.
   - `SetupArgs` (MSDN tırnak kuralları, `-cmdfile`, `argv[0]` hariç) ve `CheckEnableStartCmd` beyaz listesi (Final `+cvar`'ları düşürür).
   - Native-only anahtarlar (`-offscreen`, `-quitafter`, `-autotest`) önce ayıklanır.
3. **Süreç ortamı:**
   - `signal(SIGPIPE, SIG_IGN)` en başta.
   - `setrlimit(RLIMIT_NOFILE, min(hard, 10240))` ve loga yaz (B21).
   - `NSProcessInfo beginActivityWithOptions` (App Nap kapalı).
   - `g_EngineStartMS` ayarı.
   - `!isatty(1)` ise stdout/stderr → `~/Library/Logs/Combat Arms/client.log`.
4. **Veri kökü:** `dsi_Init`'ten önce `ltmac_PrepareDataRoot()` ve `chdir`. Bundle içindeyse `CA_MODULE_DIR` varsayılanı `Contents/Frameworks`.
5. **`MainWndProc` farkları:**
   - `SC_MOVE` → `LTEVENT_WINDOW_MOVE`.
   - `WM_INPUTLANGCHANGE` → `ltmac_LocaleKeyboardLayout`.
   - `_STRICT_CHECK_DEVICELOST` altında cihaz geri yükleme bloğu derleme dışı.
   - Erken mesaj beyaz listesi birebir (`NCDESTROY/ACTIVATEAPP/INPUTLANGCHANGE/CLOSE/DESTROY`).
   - Final konsol davranışı (tilde engelli).
6. Ana döngünün her turunda `ltmac_PoolPush/Pop` (R4).
7. `RenderMovie` portu: LOGO/nelogo/calogo; Final'de calogo ESC ile geçilemez. WP-MEDIA gelene kadar filmler zararsızca atlanır.
8. **Faz 2** (WP-RENDER R16 sonrası): `InitializeResources` 1 MB yığınlı işçi iş parçacığında, `RenderLoadingAnim` ana iş parçacığında `ltmac_PumpEvents` arasında; iş parçacığı tutamacını beklerken Cocoa olayları pompalanır.
9. Tek örnek kilidi: veri kökünde `flock`, `Connect.cfg [MutexSetup] MutexEnable`'a uyar. `g_SSFile` = `"Screenshots/Combat-Arms_"`. `ltmac_ShowAlert` → ana iş parçacığında modal `NSAlert`.
10. `-autotest <dosya>` (yalnız geliştirme): sentetik tuş/fare olayları, `screenshot <kare> <png>` (arka tampon geri okuma), `expect-log <regex>`, `wait-screen <id>`, `quit`. Tüm E2E kabul testleri bunu kullanır.

**Kabul:**

- `make e2e M=1`: logda `SwitchToScreen(SCREEN_ID_MAIN)` ve ardından giriş ekranı. PNG, WP-REF referansıyla eşikte.
- Argümansız açılış + cfg `127.0.0.1:10002` → cae-lobby logunda 10002 bağlantısı. `-authip 1.2.3.4` + cfg → cfg kazanır.
- `ulimit -n 256` + Cabin Fever yüklemesi: 105 + 105 ağaç açılıyor.
- Lobbydeyken cae-lobby öldürülür → bağlantı kopma mesajı ve çıkış kodu ≠ 141.
- `OBJC_DEBUG_MISSING_POOLS=YES` ile 2000 kare → sıfır "no pool" satırı.
- `open CombatArms.app` (cwd=/) giriş ekranına ulaşıyor.

### 2.4 WP-IFACE: Motorun kaydettiği arayüzler

**Sahiplik:** yeni `engine/sys/mac/ifaces_mac.cpp` (LocaleManager, CA_URLDownloaderFactory, CA_IHttpUploader), yeni `engine/sys/mac/app/wsinterface_mac.cpp` (CWSInterfaceImpl + CAEncryptLog), `engine/sys/mac/misc_null.cpp`. Hepsi wildcard ile derlenir; `engine.mk` değişikliği gerekmez.

**İşler:**

1. **B8:** `CWSInterfaceImpl`: `CA_WinlicenseSDK.cpp`'nin `DISABLE_SECURE_LIB_LINK` dalı (~300-345) bayt bayt; `CAEncryptLog` `Log/` altına ya da no-op. `ltmac_GetWSInterface()` güçlü tanımı.
2. **B13:** `define_interface(LocaleManager, ILocaleManager)`, international_features.cpp birebir:
   - ctor `TRADITIONAL_CHINESE`/950.
   - `IsNT()` `GetVersion`'dan (`true`).
   - `InputLangIndex` = `LOWORD(GetKeyboardLayout(0))` 0x0409 → UNSUPPORTED (BR Windows ile aynı).
   - `ltmac_LocaleKeyboardLayout` → `KeyboardLayout(lParam)`.
   - `GetUserDefaultLCID` gerekirse native kalır; compat'a dokunulmaz.
3. **B11:** `CA_URLDownloaderFactory` sınıfı CA_URLDownloader.cpp:570-594'ten aynen. `CreateURLDownloader` → `CA_CreateURLDownloader` (NULL). İsteğe bağlı faz 2: kısa zaman aşımlı `NSURLSession` + `file://`.
4. `CA_IHttpUploader`: stub factory (`CreateContext` → NULL).
5. `engine-test` için `CHECK ifaces`: üç holder NULL değil; HWID tamponunun ilk DWORD'u 0xFF2F3A99.

**Kabul:**

- `CHECK ifaces OK`.
- `make e2e M=2` (WP-NET ile): cae-lobby `CA_NAUTH` alıyor, istemci `URLInfoMgr::ParseXMLData`'dan çökmeden geçiyor.
- Lobbyde Cmd+Q → çıkış kodu 0.
- Bir oyuncu katıldığında HUD mesajı çökme olmadan çıkıyor.

### 2.5 WP-INPUT: Cocoa pencere, girdi ve user32 servisleri


**Sahiplik:**
- `engine/sys/mac/window_mac.mm/.h`
- `engine/sys/mac/app/user32_mac.cpp/.h`, `dinput_mac.*`, `macinput.h`
- `engine/sys/mac/render/cursor_mac.h` + yeni `render/arrow_cur.h` (gömülü `arrow.cur` baytları)
- `compat/win32_backend.h`, `compat/win32_user.h/.cpp`
- `engine/tools/ca_input_test.cpp`

**İşler:**

1. **B24:** Backend v+1: `SetTimer` (+`TIMERPROC`), `KillTimer`. `b_PeekMessageA` başka mesaj yokken vadesi gelen `WM_TIMER`'ı üretir; Win32 gibi birleştirilir; aynı (hwnd, id) yeniden kurulursa değiştirilir.
2. **B10:** `Post()` AppKit'e hiç dokunmaz. `MSG.pt` Cocoa olaylarından güncellenen atomik önbellekten gelir.
3. **B26:** Göreli modda DirectInput'a ham delta: `GCMouse.mouseInput.mouseMovedHandler` ya da IOHIDManager X/Y. `NSEvent` deltaları yalnız `WM_MOUSEMOVE` için.
4. `TranslateMessage` uyumlu karakter üretimi, `keyCode` + değiştirici tuşlara göre:
   - Ctrl+A..Z → 1..26; yalnız keypad Enter (0x4C) ve Return → 0x0D; Ctrl+Return → 0x0A; Delete → 0x08; Ctrl+Delete → 0x7F.
   - İsteğe bağlı ve belgelenmiş sapma: Cmd+C/V/X/A → 3/22/24/1.
   - VK bilinmese de `WM_CHAR` gönderilir. 0x5E → `VK_ABNT_C1`, F18-F20 ve 0x66 eklenir.
5. `NSTextInputClient`: ölü tuşlar ve sistem IME'leri. İşaretli metin varken `VK_PROCESSKEY`; `ApplePressAndHoldEnabled=NO`; `WM_KILLFOCUS`'ta `discardMarkedText`.
6. Caps/NumLock durumu etkinleşmede ve `GetKeyState`/`GetKeyboardState` içinde gerçek değerden okunur.
7. Tekerlek: ±120'lik çentiklere biriktirme.
8. Pano: `NSPasteboard`. `CF_UNICODETEXT` UTF-16, `SetClipboardData` veriyi hemen kopyalar, `CF_TEXT` UTF-8.
9. `ToAscii`/`ToUnicode`/`MapVirtualKey`: `UCKeyTranslate` ile (motor konsolu).
10. **R10:** `IDC_CA_ARROW` (kaynak 154): `arrow.cur` (32x32, 24 bpp, AND maskesi, hotspot 0,0) → `NSCursor`; `cursorUpdate`/cursor rect ile kalıcı. `cursor_mac.h` yorumu düzeltilir.
11. **R12:** Pencere modunda `Titled|Closable|Miniaturizable`; Resizable ve `contentAspectRatio` yok; zoom düğmesi kapalı; `FullScreenNone`.

**Kabul** (`make ENGINE_RENDERER=d3d input-test` genişletilir):

- `SetTimer(10737,100)` 1 s içinde ≥9 `WM_TIMER` üretiyor; `KillTimer` durduruyor.
- Bir pthread'den 10.000 `PostMessage`, Main Thread Checker altında sıfır ihlal.
- Ctrl+C → 0x03; keypad Enter → 0x0D; Ctrl+Backspace → 0x7F; ABNT2 düzeninde ´+a → U+00E1; 0x5E → '/'.
- 12 birimlik 10 trackpad olayı → tam bir `WM_MOUSEWHEEL(120)`.
- Pano gidiş-dönüş; Caps açıkken başlatınca `GetKeyState(VK_CAPITAL)&1`.
- İmleç görüntüsü `arrow.cur` ile piksel eşit; `styleMask` içinde Resizable yok.
- Ham fare (elle): iki farklı macOS izleme hızında aynı fiziksel süpürme aynı oyun içi dönüşü veriyor; Wine istemcisine göre ±%5.

### 2.6 WP-CRT: compat CRT'nin MSVC semantiği

**Sahiplik:** `compat/crt_compat.h/.cpp`, `compat/wcrt16.h/.cpp` (`FormatMessageW` dahil), `compat/wstring16.cpp`, `compat/ltcompat.h`, `compat/win32_kernel.h/.cpp`, `compat/hostpath.h/.cpp`, `tests/test_wcrt16.cpp`, `tests/test_win32.cpp`, `tests/test_msvc_crt.cpp`.

**İşler:**

1. **B2:** `sscanf/vsscanf/fscanf/vfscanf` sarmalayıcıları: biçim dizgesinde d/i/u/o/x/X/n üzerindeki `l` atılır; `ll`, `I64` ve `%lf` korunur. Biçim sabit olmasa bile çalışır.
2. `sprintf/vsprintf/printf/fprintf/vprintf/vfprintf` → `ltc_vformat_a` (`%I64d`, MSVC `%ld`, `%S`).
3. **B15:** `swscanf/vswscanf` 16-bit: sayısal dönüşümler, `%s/%c/%[` UTF-16'ya geri.
4. **B16:** Native `FormatMessageW`: `%n[!fmt!]`, `%%`, `%0`, `ARGUMENT_ARRAY`, `ALLOCATE_BUFFER`, `IGNORE_INSERTS`. Varsayılan `s` = `wchar_t*`, `S`/`hs` = `char*`.
5. **B25:** `clock()` = süreç başından beri monoton duvar saati; `CLOCKS_PER_SEC` 1000 (MSVC).
6. `rand/srand` MSVC LCG'si (214013/2531011, `>>16 & 0x7FFF`, `RAND_MAX` 0x7FFF). Her dylib'e statik bağlanır, modül başına durum (/MT eşdeğeri).
7. `GetTickCount/timeGetTime` uykuyu da saymalı (`mach_continuous_time`).
8. Yol alan tüm compat API'lerinde NULL koruması (`SetFileAttributesA` vb.) → FALSE + `ERROR_INVALID_PARAMETER`.
9. `ltc_resolve_path`: `\` → `/`, önce tam `stat`, `ENOENT`'te bileşen bileşen `strcasecmp`; yazmada üst dizinler çözülür. `snd_decode.cpp` `resolve_game_path` mantığı compat'a taşınır. C++ TU'larda `fopen/remove/rename` sarmalayıcıları.
10. **B28:** `__thread` değişkenleri (crt_compat.cpp:291, win32_kernel.cpp:172, 1024-1025) → `pthread_key_t` (tembel oluşturma, modül yıkıcısında silme). Hedef: dylib'ler `MH_HAS_TLV_DESCRIPTORS` taşımasın.

**Kabul** (`make test` → `test_msvc_crt`):

- `sscanf("Groups: 443","%s %lu",tag,&u32)` korumalı tamponda kanarya sağlam. CLIENTFX.rez ofset 82449'daki metin `.fxf` 443 grupla ayrıştırılıyor.
- `sprintf("%I64d",1LL<<40)` = `"1099511627776"`.
- `swscanf(L"^0xFF00FF00^",L"^%x^")` → 0xFF00FF00.
- `FormatMessageW(L"%1 entered", L"Jogador")` → `"Jogador entered"`.
- `srand(1)` sonrası `rand()` → 41, 18467, 6334, 26500, 19169.
- `Sleep(500)` boyunca `clock()` farkı ≈ 500 ±20.
- `SetFileAttributesA(NULL,…)` çökmüyor.
- Oyun dizininde `ltc_resolve_path("Game\\ETC\\cartlist.txt")` → `Game/Etc/CartList.txt`.
- `otool -hv build/game/Object.dylib | grep -c TLV` = 0. `dlopen`/`dlclose`/`dlopen(RTLD_NOLOAD)` → NULL.

### 2.7 WP-DATA: Dosya yolları, veri kökü, paketleme

**Sahiplik:**
- `patches/LIBS/ButeMgr/*` (`ButeMgr.h.patch` + yeni `butemgr.cpp.patch`)
- `patches/LIBS/UiLib/UIControl/UIControl.cpp.patch`
- `engine/sys/mac/de_file.cpp`
- yeni `engine/sys/mac/dataroot_mac.mm`
- yeni `package/` (bundle betiği, `Info.plist`, cae-lobby başlatan native launcher)

**İşler:**

1. **B3:** Her `std::ifstream/ofstream/fstream` kurulumu `ltc_resolve_path`'ten geçer (butemgr.h:749/771; butemgr.cpp:1282, 1373, 1379, 1425, 1487, 1493, 1535, 1541, 1584, 1642, 1648, 1688, 1694, 2954). `m_sAttributeFilename` olduğu gibi kalır. **WP-FINAL K1 ile birlikte etkinleşir** (Risk 2).
2. **B6:** `SeekDefaultGamePath`/`SeekDefaultDirPath` `LTCOMPAT_GAME` altında no-op.
3. `de_file`: `df_OpenTree` (`CRezMgr::Open` öncesi) ve DOS ağacı `fopen`'larında `ltc_resolve_path`. Böylece `engine.rez`↔`Engine.REZ`, `UI_SCR_Popup`↔`UI_SCR_PopUp` ve 8 `ui_hud_*` eşleşir. `df_OpenTree` hataları errno ile loglanır.
4. `ltmac_PrepareDataRoot` (K6):
   - Bundle `realpath`'i (App Translocation'a dayanıklı).
   - Veri kökünde sembolik bağlar her açılışta tazelenir.
   - Yazılabilir dizinler oluşturulur; `*_Default.prf` tohumlanır; `Connect.cfg` (`PlayAlone=1`), `CombatArms.cfg` ve `autoexec.cfg` yalnız yoksa kopyalanır.
   - İsteğe bağlı Wine kurulumundan içe aktarma (şifre aynı).
   - Yol 180 karakteri geçmez.
5. `package/`: `CombatArms.app` düzeni, dylib'ler `Contents/Frameworks`'te, ad-hoc imza, `NSAppSleepDisabled`, `LSMinimumSystemVersion`; cae-lobby `--auth-port 10002` ile. `.bak` dosyaları ve Windows ikilileri dışarıda.
6. Tek seferlik temizlik: `MacPort/Client/Game\ETC\Test*.txt` (non-Final koşunun ürettiği ters bölülü adlar).

**Kabul:**

- `test_butemgr` yeni durumları: cwd=Client klonunda `Parse("Profiles\\Player.txt")` (Blowfish) çalışıyor; `ProfileSave` + yeniden `Parse` gidiş-dönüşü geçiyor; büyük-küçük harfe duyarlı bir APFS imajında (`hdiutil create -fs "Case-sensitive APFS"`) da geçiyor.
- Case-sensitive imajdaki klonla `make e2e M=1` giriş ekranına ulaşıyor.
- İlk XML ekranında SIGSEGV yok.
- `open CombatArms.app` → veri kökü dolu. Kara listeye ekleme veri kökünde `Game/Etc/<nick>_BlackList.txt` yazıyor.
- Uygulama taşındıktan sonra bağlar tazeleniyor.

### 2.8 WP-NET: Ağ, giriş, messenger

**Sahiplik:**
- `compat/wsa_events.cpp`, `compat/include/winsock2.h`
- `compat/win32_shell.h/.cpp` (`GetAdaptersInfo`, `UuidCreateSequential`, `ShellExecute`, IP yardımcıları)
- `patches/GAME/Libs/NMWrapper/**`, `patches/GAME/Libs/DoobicClientInterface/**`
- `patches/GAME/ClientShellDLL/CombatArms/{CBAGameClientShell.cpp,ScreenXMLServerSelect.cpp,ScreenXMLLogin.cpp}.patch`

**İşler:**

1. **B7:** `__APPLE__` altında `NMWrapper::Init`/`InitNMCO` nmco çağrılarını atlar; `NMChatMgr`/`NMChatRoom` oluşturulur, `m_bCreated=TRUE`, `NM_INIT_FAILED` gönderilmez (K2).
2. **B12:** Her TCP soketinde `SO_NOSIGPIPE` (`socket()` sarmalayıcı).
3. `send/recv/connect` hatalarında `SetLastError(errno→WSAE*)`. Böylece `GetLastError()==WSAEWOULDBLOCK` (AsyncConnection:327, Connection:503/565) Windows gibi yeniden dener.
4. compat `closesocket` `g_assoc[s]` kaydını siler; nesil sayacı eklenir.
5. `WSAWaitForMultipleEvents` 5 ms'lik uyuyup yoklama döngüsü yerine `poll()` + self-pipe ile bloklar.
6. **B30:** `ClearTCPConnections` ve `AuthServerSelectAck` içinde `Stop()` (iş parçacığını join eder).
7. `GetAdaptersInfo`: tek Ethernet adaptörü, en0 MAC'i (`getifaddrs AF_LINK`), `Next=NULL`. `UuidCreateSequential` v1, düğüm alanı aynı MAC.
8. `ShellExecute("open", http/https/file)`: `LSOpenCFURLRef` (CoreServices dlopen); dönüş >32. Orijinaldeki önce küçültme davranışı korunur.

**Kabul:**

- `make e2e M=2` (cae-lobby `--auth-port 10002`): lobby logunda sırayla `CA_CRCCHECK → CA_NAUTH(admin) → CA_SERVERSELECT → CL_CHAR_LOGIN → CL_CHANNEL_ENTER`. İstemci lobbye ulaşıyor; `IDS_ERR_MESSANGER_*` kapanışı yok.
- `-Passport x` yolunda çökme yok; iki koşuda aynı MAC.
- Lobbyde boşta AsyncProc CPU <%1 (`top -l 2`).
- Lobby öldürülünce kopma mesajı çıkıyor, exit 141 yok.
- Cmd+Q → çıkış kodu 0.

### 2.9 WP-GAMEFIX: Oyun kaynak düzeltmeleri (64-bit, wchar, UB)

**Sahiplik:**
- `mk/fix_casts.py` ve ürettiği yamalar
- `patches/GAME/ClientShellDLL/CombatArms/{XMLCreateRoomPopup,ScreenXMLWaitingRoom,EquipListCtrl,ModStatusCtrl,ScreenXMLInven,ScreenXMLCosmetic,ScreenXMLModification,XMLCouponPopup,ScreenXMLQuest,CBAPlayerMgr,HUDXMLForceMark.h,HUDXMLLargeMap.h,HUDXMLProgress}.patch`
- `patches/GAME/ClientShellDLL/ClientShellShared/{CharacterInfoBox,MGMInfoMgr,ProjectileFX,ItemListMgr,CharacterInformation,CharacterFX,TriggerFX,PatternObjectFX,PolyLineFX}.patch`
- `patches/GAME/Shared/{ServerTime.cpp,GameRoomButeMgr.cpp,UberAssert.h}.patch`, `patches/GAME/Shared/CombatArms/AnimationListMgr.cpp.patch`
- `patches/_src/Shared/TypeDefine.h.patch`
- `patches/LIBS/UiLib/UIControl/{UIImage,UICheckButton}.cpp.patch`
- `patches/GAME/ClientFxDLL/spritesystemfx.cpp.patch`

**İşler:**

1. **B17:** `fix_casts` kind (c) önceliği: `OnCommand`/`SendCommand` argümanında her zaman `(uintptr_t)`. Yeniden üretme; EquipListCtrl `int nUserData` → `intptr_t`.
   - Denetlenecek liste: ScreenJoinLAN, ScreenHost, BuyItemBox:1113, GiftInputBox:1308, SellItemBox:829, XMLInboxGiftPopop:407, XMLLoginRewardPopop:149, XMLDiscard:1212, CharacterInfoBox:457/2525/2868/3492, ChoiceItemChest:355, GlobalQuickJoinCondition:272, XMLVideoPopup:794.
2. **B14:** XMLCreateRoomPopup.cpp:1352-1362 → `std::wstring` birleştirme. ServerTime.cpp:177-224 → `_snwprintf` + `wcstol`.
3. HUD anahtarları `uintptr_t`'ye genişletilir (HUDXMLForceMark, HUDXMLLargeMap); çağrı yerlerindeki kesmeler kalkar.
   - Uygulama notu (WP-GAMEFIX): HUDXMLRadar da genişletildi (LargeMap anahtarı ona geçiyor). int istemci kimliği alan sorgulara (GetClientByID, IsPlayerHasFlag, GetClientPerkBuff, ...) anahtar `KeyClientID` ile geçiyor: 32 bitten geniş anahtar (HOBJECT) INT_MIN olur, Win32'de olduğu gibi hiçbir istemciyle eşleşmez.
4. `sizeof(pointer)` yerleri Win32 bayt sayısına: GameRoomButeMgr:592/600, MGMInfoMgr:847, ScreenXMLQuest:377, UIImage:27, AnimationListMgr:7442, UICheckButton:128, TypeDefine.h:2757 (`memset(this,-1,4)`).
5. `struct tm` alanlarına sıfır ilk değer ve `tm_isdst` (ServerTime:12-73, ItemListMgr:659/1392, CharacterInformation:617).
6. Görünür etkisi olan float → unsigned dönüşümler int üzerinden (CBAPlayerMgr:1814-1827, spritesystemfx:785, PolyLineFX, HUDXMLProgress:495). ProjectileFX:1165 `acos` [-1,1]'e sıkıştırılır.
   - Uygulama notu (WP-GAMEFIX): PolyLineFX renkleri ve alfası `UpdateColorAlpha`'da 0..255'e sıkıştırılıyor; dönüşüm tanımlı, yama yok. HUDXMLProgress:495 yalnız pozitif değer görüyor.
   - `acos` sıkıştırması **uygulanmadı**, davranış 1:1 kalıyor: `fCos` Win32'de de `float`'a yuvarlanıyor (/fp:precise), 1+ulp olabiliyor ve MSVC `acos` NaN veriyor. NaN ile dört açı testi de yanlış, hedef kabul ediliyor. arm64 `acosf` da NaN verir; sıkıştırma bu hedefi reddederdi.
7. `UberAssert` `_asm int 3` → `__builtin_debugtrap()`.

**Kabul:**

- WP-FINAL'in nm denetimi (geniş stream sembolleri 0) hata modunda geçiyor.
- Oyun loglarında `-Wsizeof-pointer-memaccess`/`-Wsizeof-array-argument` uyarısı 0.
- `-Wshorten-64-to-32` raporunda `OnCommand`/`GetUserData` yollarında işaretçi daraltması 0.
- `make e2e M=3`: oda oluşturma popup'ında modlar dolaşılınca etiketler Wine referansıyla aynı. Bekleme odasında ad ve şifre değiştirilince çökme yok; cae-lobby yeni adı alıyor.
- `make DEBUG=1 game` derleniyor.

### 2.10 WP-SERVER: In-process tek oyunculu sunucu

**Sahiplik:**
- `patches/GAME/Shared/CommonUtilities.h.patch`
- `patches/GAME/ObjectDLL/**` (AIAssert dahil)
- `patches/GAME/ClientShellDLL/CombatArms/CBAConnectionMgr.cpp.patch`
- `patches/ENGINE/runtime/server/**`
- `engine/sys/mac/dsys_interface.cpp`, `engine/sys/mac/ltlibraryloader.cpp`
- `engine/tools/ca_server_test.cpp`

**İşler:**

1. **B19:** `#define LINKTO_MODULE(n) extern int g_n##n; static int* s_pn##n __attribute__((used)) = &g_n##n;`. `-force_load` kullanılmaz: Windows'ta hiç bağlanmamış üyeleri de çeker.
2. **B22:** `ca_server_test`:
   - headless init (105 ağaç), `new CServerMgr`, `SetGameConVar("IsSinglePlay","TRUE")`, `NetGame{m_bStandAlone=1}`, `AddResources`, `Listen("local")`.
   - `SendServerAppMessage(SERVERSHELL_SINGLEPLAY_SETWORLD, Mode18/Map18)`, ardından N kare `Update`.
   - İkinci bir `StartupLocal`/teardown döngüsü.
3. **B28:** Object.dylib boşaltılabilir olmalı (WP-CRT işi 10). Yedek: `dsi_LoadServerObjects` her yüklemede `$TMPDIR`'e benzersiz bir kopya alır (`bFileCopied=true`; Windows'taki `GetOrCopyFile` karşılığı).
4. `FindServerModule` PE yedeğine düşmez; "native Object.dylib yok" açıkça raporlanır.
5. `CreateMyLobbyUserInfo`: `char szMsg[513] = {}` + `std::ends`.
6. `dsi_MessageBox`/`dsi_DoErrorMessage` → `ltmac_ShowAlert` + stderr. `dsi_GetVersionInfo` → `LT_ERROR` (Windows gibi). `dsi_SetupMessage` Engine.rc STRINGTABLE'dan.

**Kabul:**

- `nm Object.dylib` WorldProperties, StartupCommand, SlidingDoor, RotatingDoor, AINodeGuard, LightGroup, ScaleSprite sınıflarını içeriyor. `_Class__` sayısı bağlanan TU'lardaki `BEGIN_CLASS` sayısına eşit (≥147+57).
- `make ENGINE_RENDERER=d3d server-test`:
  - konsolda 0 "class not found";
  - CABINFEVER yüklü; AIVolume, AINode ve GameStartPoint sayıları >0;
  - `CCooperativeMissionMgr` oluşturuldu; 30 sn simülasyonda ≥1 `CAIHuman`;
  - ikinci döngüde `m_pRewardCalculateButeMgr` taze ve `AllGotoNodeSet` boş;
  - çıkış kodu 0.

### 2.11 WP-RENDER: d3d9metal ve render_a

**Sahiplik:** `d3d9metal/**`, `patches/ENGINE/runtime/render_a/**`, `patches/ENGINE/runtime/render_b/**`, `engine/tools/ca_engine_window.cpp`.

**İşler:** Bölüm 3'teki R13, R1, R14, R4, R3, R2, R17, R16, R15 ve R18 bu sırayla.

**Kabul:** Bölüm 3'teki testler, ek olarak:

- `make world-test`: CABINFEVER render verisi yükleniyor (114 blok, 39 dünya modeli, 1027 bölüm; akış bayt 11222177'de bitiyor). Camera00 (-442,-1963,-992) ve 2 GameStartPoint kameralarından PNG'ler WP-REF referanslarıyla eşikte.
- `MTL_DEBUG_LAYER=1` altında hata yok.

### 2.12 WP-TEXT: GDI → CoreText sadakati

**Sahiplik:** `engine/sys/mac/render/gdi_coretext.cpp`, `gdi_mac.h`, `patches/ENGINE/runtime/kernel/src/sys/win/{text_mgr,system_font,string_texture_mgr}.cpp.patch`, `patches/ENGINE/runtime/ui/**`, `tests/test_gdi_text.cpp`.

**İşler:** R5 → R9 → R8 → R6 → R7 → R11 (bölüm 3).

**Kabul** (`test_gdi_text`; altın değerler GDI/Wine'dan):

- Tahoma Bold `lfHeight` 14/16 → `tmHeight` 14/16 (ppem 12/13). Akzidenz_hs 13 → 13, 11 → 10.
- `tmAveCharWidth`: Akzidenz 13 → 10; Tahoma Bold 14 → 6.
- Genişlikler: Tahoma Bold h16 "LOGIN" 37, "Cabin Fever" 75, "Fireteam" 56; h14 "Create Room" 80, "Waiting for players..." 128; Arial h18 "AVATAR" 64.
- Tahoma ppem 12 kaplama tamponunda yalnız 0/255 değerleri.
- `lfWidth = 1.25 × ort.` iken genişlik oranı ≈ 1.2.
- `CreateSurfaceFromString` boş olmayan yüzey döndürüyor.
- Giriş, lobby ve oda ekran görüntüleri WP-REF referanslarıyla eşikte.

**FONTS paketi bulguları (2026-10-28, `run.sh fonts` / `fontshd`, `LTMAC_GDI_TRACE=2`):**

- Görünen bütün metin (giriş, lobby, mağaza, oda, HUD, skor tablosu, sohbet) üç fonttan çiziliyor: Akzidenz_hs_Bold, Akzidenz_hs_light, number_hs. Üçünde de TrueType talimatı yok (fpgm/prep yok, glif programı yok). Windows GDI'de otomatik hinting olmadığı için Windows da bunları hint'siz çizer. Tahoma, Arial, Century Gothic, LCD, OCR A ve Aero oluşturuluyor ama bu ekranlarda hiç metin çizmiyor. "휴먼엑스포" (LAYOUT.TXT SysFont10/15) orijinal kodda da `mbcs_to_wide(CP_UTF8)` ile bozuluyor; Windows'ta da eşleşmez, Arial'e düşer.
- Gri metin Windows'ta doğrusal kaplama değil. GDI, `ANTIALIASED_QUALITY` metni 24/32 bpp DIB'e glifin GGO_GRAY4 seviyeleriyle (her piksel 4x4 alt örnek, 0..16) ve sabit bir yoğunluk rampasıyla çizer: siyah üstüne beyazda seviye 8 = 0xbd (%74), seviye 4 = 0x8c (%55), seviye 1 hiç çizilmez (Wine dibdrv `ramp[17]`, `get_range`, `aa_color`; Wine'ın gdi32 `dib.c` `draw_text_2` testi bunu Windows'ta `ExtTextOut` ile karşılaştırır, broken/todo yok). Oyun metni siyah üstüne beyaz çizip bir renk kanalını alfa olarak kullandığı için (`string_texture_mgr.cpp`, `cuivectorfont.cpp`) bu rampa doğrudan metnin alfasıdır. Native önceden CoreGraphics kaplamasını doğrusal karıştırıyordu: UI metninin alfası Windows'tan %11-23 düşüktü ve h 14 'E'nin %47 kaplı üst satırı 189 yerine 120 çiziliyordu (koyu zeminde neredeyse görünmez). `gdi_coretext.cpp` artık her gri glifi 4x4 tarıyor, seviyeleri glifle saklıyor ve GDI'nin rampasıyla karıştırıyor. `test_gdi_text` "unhinted grey": her piksel bir rampa değeri, seviye 1 yok, seviye/16 toplamı glif alanına eşit, 'E' üst satırı 0xbd, (128, 64, 32) zemin üstünde kırmızı (223, 47, 23). Genişlikler, metrikler ve black box'lar değişmedi. Yükseklik eşlemesi doğru: pozitif `lfHeight` hücre yüksekliği, h 14 → ppem 12, 'E' 8.47 px (8 tam satır + 4 alt satırdan 2'si).
- Wine ekran görüntülerindeki %8-16 daha geniş metin FreeType'ın autohinter'ından geliyor (ilerlemeler yukarı yuvarlanıyor, 8.47 px'lik büyük harf 9 tam satıra oturuyor; `gdi_measure_wine-11.18.txt`: h 14 w 13 başlık 466, GDI kuralı 403). Daha kalın görünüm ise büyük ölçüde GDI'nin rampası: Wine onu Windows'tan almış, native artık aynısını yapıyor. Oyunun kendi yerleşimi Windows genişliklerinin native ile aynı olduğunu gösteriyor: Wine'da karakter oluşturma metni 3 satıra taşıp isim kutusunun üstüne biniyor ve oda ayarlarında "Difficulty" kutunun altında "Difficult" diye kesiliyor; native'de ikisi de tasarlandığı gibi sığıyor.
- Fiziksel boyut: arayüz 1024x768 birimlerinden ekrana gerilir, tam ekranda metin ekran yüksekliğiyle orantılıdır. 16" MacBook Pro'da 1728x1117 tam ekranda giriş başlığının büyük harf yüksekliği 12 px = 2.40 mm (ekran 223 mm yüksek). Aynı metin 17" 4:3 monitörde 1024x768'de 8.47 px = 2.86 mm (%19 büyük), 19" 5:4 monitörde 1280x1024'te 10.6 px = 3.11 mm (%30 büyük). Bu bir font hatası değil.
- Açık: hint'li fontlar (Tahoma vb.) için TrueType yorumlayıcısı yok; bu ekranlarda kullanılmadıkları için görünür etkisi yok.

### 2.13 WP-MEDIA: Video ve ses ekleri


**Sahiplik:**
- `sound/**`, `mk/sound.mk`
- `engine/sys/mac/video_null.cpp` → yeni `engine/sys/mac/video_mac.mm` + `engine/sys/mac/bink_shim/`
- `patches/ENGINE/runtime/kernel/src/sys/win/{videomgr,binkvideomgrimpl}.cpp.patch`
- `game/stubs/bandicap_native.cpp` (game.mk girişi WP-FINAL'den istenir)
- `package/transcode_movies.sh`

**İşler:**

1. **B27:** ~~`ffmpeg` ile 24 `.bik` → `.mov`~~ → native Bink 1 çözücüsü (K5): `.bik` doğrudan oynatılır (`make bink-test`, `tests/autotest/e2e/run.sh m6`); `.mov` yolu yalnızca yedek.
   - `binkw32` shim'i AVAssetReader üzerinde: `BinkOpen`, `DoFrame`, `CopyToBuffer`, `NextFrame`, `Wait`, `Close`, `SetVolume`, `SetSoundSystem`; `X.bik` → `X.mov` eşlemesi.
   - Orijinal `BinkVideoMgr` çizimi değişmez (`UpdateTexture`, `XYZRHW` fan).
2. Film sesi için `native/sound`'a PCM itme API'si: oynatılan kare saatini verir; kazanç `volume/32768`.
3. Native `IBandiCapture::CaptureImage` → JPG kalite 95, aynı dosya adı. Video kaydı stub kalır.
4. Faz 2:
   - `AIL_room_type`/`set_room_type` Miles 9.3L oda tablosu + `do_reverb` portu.
   - 2 kutuplu alçak geçiren filtre ve `SS_calculate_3D_channel_levels` portu.

**Kabul:**

- Cabin Fever `PLAYCINEMA CabinFeverMove1..3` → 97/132/168 kare, 3.2/4.4/5.6 sn (±1 kare).
- nelogo 30 kare; calogo 95 kare, 24 fps, sesli; ESC calogo'yu geçmiyor (Final).
- `make sound-test` yeşil. PCM akış testi: 1 kHz sinüs offline RMS ±0.5 dB.
- F13/PrtSc → `Screenshots/Combat-Arms_00.jpg` (tarih bindirmesiyle).

### 2.14 WP-EMU: cae-lobby uyumu

**Sahiplik:** `MacPort/cae-lobby/**`. `mk/wirelayout.py` ve `Source/src/Shared` yalnız okunur.

**İşler:**

1. Paket yapıları ve ID enum'ları Release_BR tanımlarıyla `Source/src/Shared`'dan yeniden üretilir ya da doğrulanır (`i686-pc-windows-msvc` probu + `offsetof`).
   - Düzeltilecek boyutlar: `CLR_CharLogin` 148, `_CHANNEL_INFO` 94, `CLR_RoomCreate` 816 (tam gövde), `CAR_ErrorMsg` 1058, `CA_NAuthEx` 866 (şifre okunur), `CA_CharCreate` 46.
   - ID kaymaları: `CL_WORD_FILTER..CL_MGM_CLIENT_MSG` (+2) ve `LC_WHISPER..LC_MGM_UPDATE_MISSION_INFO` (−1).
2. **B29:** `CL_SINGLE_PLAY_END` tam `CLR_SinglePlayEnd` gönderir (abuse, time, `used_ticket=-1`, ödüller -1).
3. Varsayılan `--auth-port 10002`.

**Kabul:**

- Layout denetleyicisi Source/src/Shared Win32 boyutlarına karşı gönderilen/alınan tüm yapılarda 0 uyuşmazlık.
- Native istemcide `m_ftCreateDate` doğru, tüm kanallar listede, `_ROOM_VOICE_CHANNELS` sıfır, sonuç ekranında ödüller -1.
- Wine istemcisiyle mevcut `tests/test_accept.py` hâlâ geçiyor.

### 2.15 WP-REF: Referans ve QA (kod değiştirmez)

**Sahiplik:** `tests/reference/**`, `tests/autotest/m*.txt`.

**İşler:**

- Wine sürümünden aynı profil, 1280x800 ve pencere modunda referans görüntüler: giriş, sunucu seçimi, lobby, oda popup'ı, bekleme odası, 3 Cabin Fever kamerası. Yöntem: Engine.exe PrtSc ya da kullanıcı izniyle `screencapture`.
- Wine altında küçük bir Win32 ölçüm programıyla GDI altın değerleri (`tmHeight`, `tmAveCharWidth`, `GetTextExtentPoint32`).
- M1-M5 betikleri.

**Kabul:** Her referans dosyası üretim komutu ve SHA ile kayıtlı; M1-M5 betikleri WP-HOST `-autotest` ile çalışıyor.

### 2.16 Kilometre taşları (uçtan uca kabul)

| M | Hedef | Gerekenler (kritik yol) | E2E testi |
|---|---|---|---|
| **M1** | Giriş ekranı | WP-0, WP-FINAL 1-4, WP-CRT 1, WP-DATA 1-3, WP-HOST 1 | `make e2e M=1`: `SCREEN_ID_LOGIN` kuruldu, PNG eşikte, kapanış mesajı yok |
| **M2** | Lobby | + WP-IFACE 1-3, WP-NET 1-3, WP-HOST 2-3, WP-INPUT 1-2 | admin/admin → lobby; cae-lobby log dizisi (2.8) |
| **M3** | Oda + başlatma | + WP-GAMEFIX 1-2, WP-CRT 3-4, WP-IFACE (LocaleManager) | Popup → `GAMEROOM Mode18 SCOP`, `Map18 Cabin Fever` → bekleme odası → Start → cae-lobby `CL_SINGLE_PLAY_START`; istemci `SERVERSHELL_SINGLEPLAY_SETWORLD` gönderiyor |
| **M4** | Cabin Fever yüklü | + WP-SERVER 1-2, WP-RENDER R13, WP-HOST rlimit | `GS_PLAYING`; oyuncu doğuyor; AI >0; ısınma sonrası p95 kare süresi <16.7 ms |
| **M5** | Oynanabilir 1:1 | + WP-FINAL `szConfigLines`, WP-INPUT 1-3, WP-RENDER R1-R4, WP-TEXT, WP-MEDIA 1-2 | 5 dk betikli oyun (hareket, ateş, silah değişimi) → `MISSIONCOMPLETE` → 3 sinematik → sonuç ekranı → lobby → **ikinci maç** → Cmd+Q, çıkış kodu 0 |

### 2.17 WP'ler arası sözleşmeler

| Sözleşme | Sağlayan | Kullanan | Nerede |
|---|---|---|---|
| `ltc_resolve_path` | WP-CRT (iskelet WP-0'da) | WP-DATA (ButeMgr, de_file), WP-MEDIA | `compat/hostpath.h` |
| `ltmac_GetWSInterface`, `ltmac_LocaleKeyboardLayout` | WP-IFACE | WP-HOST | `engine/sys/mac/ltmac_hooks.h` |
| `ltmac_PrepareDataRoot` | WP-DATA | WP-HOST | aynı |
| `ltmac_ShowAlert`, `ltmac_PoolPush/Pop` | WP-HOST | WP-SERVER, WP-RENDER | aynı |
| `LTCompatUser32Backend` v+1 (`SetTimer`, `KillTimer`, `*Clipboard*`, `ToUnicode`, `MapVirtualKey`) | WP-INPUT | compat `win32_user.cpp` (aynı WP) | `compat/win32_backend.h` |
| Device-wide recursive mutex (`D3DCREATE_MULTITHREADED`) | WP-RENDER R16 | WP-HOST işi 8 | d3d9metal |
| `videomgr`/`binkvideomgrimpl` engine.mk girişi | WP-FINAL | WP-MEDIA | `mk/engine.mk` |


---

## 3. Uygulanacak renderer inceleme düzeltmeleri

Onaylanmış bulgular ve gap haritasının renderer maddeleri, tekilleştirilmiş halde. Gamma bulgusu iki kez raporlanmıştı, tek madde yapıldı. Düzeltmeler doğrulayıcıların düzeltilmiş önerileridir.

**Uygulama sırası:**
- WP-RENDER: R13 → R1 → R14 → R4 → R3 → R2 → R17 → R16 → R15 → R18
- WP-TEXT: R5 → R9 → R8 → R6 → R7 → R11
- WP-INPUT: R12, R10

| # | Bulgu (önem) | Düzeltme | Test | WP |
|---|---|---|---|---|
| **R13** | Render block çocuk indeksi `size_t` (**blocker**) | `d3d_renderblock.cpp.patch`: `uint32 nIndex` okunur; `uintptr_t` ile işaretçiye; `FixupChildren` sentinel karşılaştırması tutarlı | CABINFEVER.DAT yükleme testi (114 blok, 39 WM, akış sonu 11222177) | RENDER |
| **R1** | D32 seçiliyor → stencil hiç temizlenmiyor; tarayıcı/PDA katmanında iz bırakıyor (maj) | `CheckDeviceFormat` ve `CheckDepthStencilMatch` derinlik kullanımı için D32, D24X4S4 ve D15S1'de `D3DERR_NOTAVAILABLE` döner; motor D24S8'e düşer. Yeni DS dokularına `needsInitClear` (ilk `beginPass`'te depth 1.0, stencil 0 Clear). `d3d_GetDepthStencilBits`'e dokunulmaz. | Konsolda "ZBuffer Depth: 24, Device Depth: 8"; kare 2'de `EQUAL 1` testi 0 piksel | RENDER |
| **R14** | FF varyantları arasında konum değişmezliği yok; `ZFUNC EQUAL` ışık haritası, dinamik ışık ve gölge geçişleri (maj) | `float4 pos [[position, invariant]]` + tüm kütüphanelerde `MTLCompileOptions.preserveInvariance=YES`; tek kanonik konum ifadesi | Aynı ağ, iki vertex varyantı, `ZFUNC EQUAL` → %100 kaplama | RENDER |
| **R4** | Autorelease pool yok: kare başına 2 AGX encoder sızıyor (200 karede 402 satır; 77.4 → 81.4 MB / 12000 kare) (maj) | d3d9metal `beginPass`/`renderToSurface`/`Present`/`blitEncoder` içinde encoder yerel `@autoreleasepool` ile oluşturulur. Döngü başına pool: `client_app` (WP-HOST) ve `ca_engine_window` (WP-RENDER). `Present` içinde bir önceki pool'u pop etme yöntemi kullanılmaz. | `OBJC_DEBUG_MISSING_POOLS=YES ca_engine_window --frames 200` → 0 satır; ayak izi düz | RENDER (+HOST) |
| **R3** | Gamma rampası pencere modunda uygulanıyor; D3D9'da yalnız tam ekranda (maj) | `D3D9MDevice::Reset` `pp.Windowed`'ı kopyalar. `Present`'te `Windowed==TRUE` ise identity LUT. `Get`/`SetGammaRamp` saklamaya devam eder. `d3d_draw` patch'i değişmez. | windowed=1 + ScreenGamma 1.1557: geri okunan arka tampon == sunulan görüntü; windowed=0'da rampa uygulanıyor | RENDER |
| **R2** | `D3DSAMP_MIPMAPLODBIAS` yok sayılıyor; render_a her bağlamada -1.0 veriyor (Engine.exe'de doğrulandı) (maj) | Aşama başına float bias PS uniform'larında; ffgen `tN.sample(sN, uv, bias(U.lodBias[N]))` (2D ve küp); ps.1.x ve efekt yolları; `D3DPRASTERCAPS_MIPMAPLODBIAS`; README'deki "yok sayılan" kaydı silinir | 512² DXT1 eğik düzlemde seçilen mip, yazılımsal referansla eşleşiyor | RENDER |
| **R17** | Dünya render yolu arm64'te hiç çalışmadı (maj) | `ca_engine_window --world WORLDS\CABINFEVER.DAT --camera x,y,z,p,y`: sis, gökyüzü, `LightmapTFactor`, ışıklı iskelet model; PNG çıktısı | `make world-test` + `MTL_DEBUG_LAYER=1` | RENDER |
| **R16** | `D3DCREATE_MULTITHREADED` uygulanmıyor | Cihaz geneli recursive mutex: her `IDirect3DDevice9` ve kaynak giriş noktasında, bayrak verildiyse | İki iş parçacığından doku oluşturma + çizim stres testi | RENDER |
| **R15** | Shader ısıtma bağlı değil (min) | common_init.cpp patch'i: `d3d_Init`'te `PrecompileShaderKeys("~/Library/Caches/CombatArms/d3d9m_keys.bin")`, `d3d_Term`'de `SaveShaderKeys`; Fireteam koşusundan tohum dosyası | İkinci Cabin Fever koşusunda MSL derlemesi kaynaklı >50 ms kare yok | RENDER |
| **R18** | Logda `CheckDeviceType false` | `BuildDeviceList` → d3d9metal `CheckDeviceType` hangi biçim/pencere kombinasyonunu reddediyor, tespit edilip D3D9 davranışına uydurulur | Konsolda uyarı yok; mod listesi Windows ile aynı | RENDER |
| **R5** | Pozitif `lfHeight` kesirli boyut ve `tmHeight=lfHeight+1` veriyor (maj) | Tam sayı ppem: negatifse `-lfHeight`; pozitifse VDMX varsa VDMX, yoksa `round(h·upem/(winA+winD))`. Ascent/descent = `floor(win·ppem/upem+0.5)` ya da VDMX; `ceil` yok. | 2.12 tablosu | TEXT |
| **R9** | `tmAveCharWidth` 'x' ilerlemesinden alınıyor (min) | OS/2 `xAvgCharWidth·ppem/upem`. R8 ile **aynı ölçü** kullanılmalı. | Akzidenz 13 → 10 | TEXT |
| **R8** | `lfWidth` yok sayılıyor; 1280x800'de UI metni Windows'ta yatay ~1.2 gerili (maj) | `lfWidth≠0` ise CTFont matrisi `ScaleX(lfWidth/nat)`; bold/italic kopyasında da aynı matris; `aveCharWidth=lfWidth` | Genişlik oranı ≈1.2 | TEXT |
| **R6** | CTLine kesirli, kerning'li ilerlemeler (maj) | Glif glif yerleşim: `CTFontGetGlyphsForCharacters`, hdmx (yoksa yuvarlanmış ilerleme); tam sayı kalem; kerning ve ligatür yok; `CTFontDrawGlyphs`; `GetGlyphOutline`/`GetCharABCWidths` aynı ilerlemeleri verir | Genişlik altın değerleri | TEXT |
| **R7** | gasp yok sayılıyor; Tahoma 9-16 ppem Windows'ta bi-level (maj); gri metin doğrusal karıştırılıyor, Windows'tan ince (maj) | gasp aralığında `DOGRAY` yoksa AA kapalı, tam sayı konum, 0/255 kaplama. Gri: GGO_GRAY4 seviyeleri (4x4 alt örnek) ve GDI'nin yoğunluk rampası (seviye 8 = 0xbd, seviye 1 çizilmez). Piksel eşitliği için isteğe bağlı FreeType TrueType yorumlayıcısı (MONO ve gri). | Kaplama değerleri, 'E' üst satırı 0xbd | TEXT |
| **R11** | `text_mgr`: 16 bpp DIB reddediliyor, beyaz fırça (min) | `ltmac_CreateDIBSection` 16 bpp BI_RGB X1R5G5B5 kabul eder (`putPixel` dahil). `FillRect` `BLACK_BRUSH` ile. `charExtra` her glife (R6'dan sonra). | `CreateSurfaceFromString` boş değil | TEXT |
| **R10** | `IDC_CA_ARROW` yerine sistem oku (maj, kozmetik) | 2.5 işi 10 | 2.5 kabul | INPUT |
| **R12** | Pencere yeniden boyutlanabilir ve zoom'lanabilir (min) | 2.5 işi 11. `WS_POPUP` başlık çubuğu iddiası yanlıştı (tam ekran zaten borderless); SetWindowLong → Cocoa eşlemesi gerekmez. | `styleMask` | INPUT |

---

## 4. Stub kalacaklar (gerekçeleriyle)

| Bileşen | Karar | Gerekçe |
|---|---|---|
| Vivox | Derlenmez | `_USE_VOICECHAT` yalnız RU özellik sayfalarında |
| Steam, Overlay | Derlenmez | `_FINAL+VERSION_US` / `OVERLAY_RU` |
| XignCode, EAC, HackShield | `SetXignCodeInstance(NULL)` | `_USE_XIGNCODE`/`_USE_EAC` tanımsız; Final_BR'nin `_ENABLE_XIGNCODE`'u bilinçli dışarıda (K1) |
| WinLicense VM ve bütünlük denetimi | Kapalı. **CWSInterface ise gerçek** (non-secure dal) | `DISABLE_SECURE_*`; HWID sabit = Release_BR davranışı (K3) |
| Nexon messenger | Offline başarılı init, gerisi başarısız (K2) | Sunucular ölü; arkadaş/sohbet Windows'ta da artık çalışmıyor |
| URL indirici | Factory kayıtlı, indirici NULL (sonra `NSURLSession` isteğe bağlı) | Nexon URL'leri ölü; Windows'ta da banner yok |
| HTTP uploader, CA_ThreadPool işçileri | Stub factory, boş havuz | BR'de ekran görüntüsü yükleme sunucu dizgesi boş, erken dönüş |
| Gömülü IE panelleri (Klan, Yardım, Etkinlik, Web şarj) | Boş çerçeve | İçerikler ölü Nexon sayfaları; WKWebView sonra isteğe bağlı |
| YouTube yükleme, Bandicam video kaydı | Stub | Fireteam yolunda yok. **Ekran görüntüsü stub değil**, native JPG (WP-MEDIA). |
| GenerateHash / CRC | Hashler 0 (`CreateFileMapping` NULL) | cae-lobby denetlemiyor; gerekirse `Connect.cfg [CRC] On=1` |
| Registry, DxDiag, D3D9Ex, MSAA, ENGINE2/HD, model paylaşımlı belleği | Stub / yok | Release/Final_BR yolunda etkisiz ya da varsayılan kapalı |
| InputSim, CA_DebugManagerClient, eTracer, çökme işleyicileri | Yok | `_DEBUG` / Final_US / boş dosya; BR motoru işleyici kurmuyor |
| Oyunun IME arayüzü (GUICandidateList vb.) | Yok | BR'de devre dışı; sistem IME'si `NSTextInputClient` ile |
| Parsexml stub'ı | **Kaldırılır** | Kütüphane hiç bağlanmıyor; gerçek yükleyici UiLib `::LoadScreenXml` |
| Reverb / EAX odaları | Faz 2 (şimdilik `AIL_room_type`=-1) | Cabin Fever'daki 24 SoundFilter'ın tamamı UnFiltered; etkilenen 9 harita yol dışı |
| 24-bit WAV'ı Windows gibi bozuk çalma | Taklit edilmez | Miles hatası; yalnız boss haritaları |
| `WM_CHAR` için CP1252 | Taklit edilmez (K8) | UTF-16 üst küme; belgelenir |
| x87 24-bit hassasiyet | Taklit edilmez (K7) | Yerel sunucu ve istemci kendi içinde tutarlı |
| İş parçacığı öncelikleri, joystick, çoklu monitör | Yok / isteğe bağlı QoS | Fireteam yolunda gözlenebilir etkisi yok |

---

## 5. Riskler

| # | Risk | Etki | Azaltma |
|---|---|---|---|
| 1 | K1 (`_FINAL`) test edilmemiş dalları açıyor (173 GAME + 26 motor + 2 LIBS dosyası) | Yeni derleme ve çalışma zamanı hataları | WP-FINAL denetim listesi, vtable düzeni karşılaştırması, `CA_CONFIG=release` yedeği, yedek plan (K1 notu) |
| 2 | **Veri bozma:** ButeMgr yol düzeltmesi Final anahtarları olmadan girerse `Profiles/player.txt` ve `Game/Etc/*` şifresiz ya da yanlış içerikle üzerine yazılabilir. Kullanıcı daha önce git ile veri kaybı yaşadı. | Gerçek profil ve ayarlar kaybolur | B3 ile K1 aynı birleştirmede. Tüm testler `CA_GAME_DIR` = APFS klonu. Öncesinde `MacPort/Client` yedeği. |
| 3 | Paralel derlemelerin aynı `build/` ve stage dizinini kullanması; `mkpatch.sh --all` | Birbirinin yamasını yakalama, bozuk derleme | 2.0 kuralları: ayrı `BUILD`/worktree, tek dosya sahipliği, `--all` yasak |
| 4 | Arama yanlış negatifleri (ugrep `-I --ignore-files`) | "Yok" sanılan sorunlar | `command grep -a -r`; `native/build` için `rg -uuu -a` |
| 5 | Object.dylib TLV yüzünden boşaltılamıyor; statik ltcompat modül başına ayrı `GetLastError`/TLS veriyor | İkinci maçta eski durum; modüller arası hata kodu farkı | WP-CRT işi 10 + WP-SERVER geçici kopya yedeği. Gerekirse ltcompat'ı motorun içe aktardığı tek dylib'e taşıma seçeneği değerlendirilir; rand durumu modül başına statik kalmalı. |
| 6 | Görsel 1:1 için referans eksik (ekran kaydı izni yok) | Metin ve render sadakati ölçülemez | WP-REF: Wine PrtSc ya da izinli `screencapture`; GDI altın değerleri Wine'dan |
| 7 | Lisans: FFmpeg LGPL, Miles kaynağı tescilli, fontlar | Dağıtım sorunu | K5 (yalnız paketleme anında CLI); Miles'tan yalnız rutin portu, hukuki karar kullanıcıda; Tahoma paketlenmez (sistem fontu) |
| 8 | cae-lobby'nin Wine ile çalışması doğruluk kanıtı sayılmaz (struct ve ID kaymaları) | Native istemcide belirsiz veri | WP-EMU layout denetleyicisi |
| 9 | Threaded init: AppKit/Metal iş parçacığı güvenliği | Yarış, çökme | Önce senkron + `PostInitializeResources`; iş parçacıkları ancak R16 sonrası |
| 10 | Performans: MSL derleme takılmaları, 5 ms yoklama, App Nap | Takılma, lobby zaman aşımı | R15, WP-NET işi 5, WP-HOST App Nap |
| 11 | FP farkları (x87 24-bit, FMA) | AI ve çarpışma sınır durumlarında sapma | K7 + `ca_server_test` ile Wine karşılaştırması |
| 12 | `fix_casts`'ın gizlediği kalan işaretçi daraltmaları | Gecikmeli çökmeler | `-Wshorten-64-to-32` raporu, `sizeof`-pointer `-Werror` |
| 13 | Bundle: sembolik bağ + imza + App Translocation; büyük-küçük harfe duyarlı birimler; MAX_PATH (260) tamponları | Finder açılışında eksik veri | WP-DATA testleri (duyarlı imaj, taşıma, 180 karakter sınırı) |
| 14 | Başlık yaması (`ltbasedefs.h`) ve `-MD` değişikliği tam yeniden derleme gerektiriyor | Uzun derleme, eski nesneler | WP-0'da temiz derleme; `.PRECIOUS` düzeltmesi commit edilir |

---

## Ek A: Tekilleştirme haritası (bir gap birden çok raporda geçiyordu)

| Birleşik madde | Kaynak raporlar |
|---|---|
| B5 `PostInitializeResources` | boot, screens |
| B8 `SetWSInstance`/CWSInterface | boot, netauth, screens |
| B11 URL indirici factory | boot, xmlui, screens, media |
| B13 ILocaleManager | boot, gui, screens, media |
| B9 CombatArms.cfg / CA_CmdLineArgs / `Ver` | boot, netauth, screens, data |
| K1 Final_BR (anahtarlar, `szConfigLines`, Final adları) | boot, xmlui (XML şifresi), data, eleştirmen (LTCOMPAT kısmen) |
| B7 NMWrapper | netauth, screens |
| B24 SetTimer | boot, screens, ingame (bıçak duraklatması Final'de yok) |
| B16 FormatMessageW | screens, ingame |
| B15 swscanf, B14 geniş iostream | screens, ingame, eleştirmen |
| B17 fix_casts kesmeleri | screens, eleştirmen |
| B27 Bink | boot, screens, render, media, data |
| B21 fd limiti | server, data |
| Büyük-küçük harf / ters bölü yolları | boot, data, screens (ButeMgr) |
| GetAdaptersInfo / MAC | netauth, screens |
| Pano | gui, screens |
| rand/srand | ingame, server |
| `tm_isdst` | screens, ingame |
| `-ffp-contract` | ingame, server, boot (FPU) |
| B10 PostMessage ana iş parçacığı dışında | screens |
| R2 MIPMAPLODBIAS, R3 gamma | render gap + inceleme bulguları (gamma iki kez) |
| WM_CHAR CP1252 | boot, gui |

**Bayat veya yanlış olduğu için düşürülenler:**
- ObjShared 11 TU derleme hatası ve "Object.dylib hiç bağlanmadı" (Object.dylib 22:11'de bağlandı, 147 sınıf).
- GUIEditCtrl, UiLib, ItemCategoryMGR derleme hataları.
- HookWindow LP64 (yamalı).
- "D3D9MDevice sanal değil, ikinci statik kopya" (`-Wl,-U` ile tek kopya).
- "Her anahtar yalnız `_FINAL` altında" iddiası (3'ü `LTCOMPAT_RETAIL_DATA` ile açık; geri kalanı K1 ile).
- R12'deki "WS_POPUP başlık çubuğu" iddiası.