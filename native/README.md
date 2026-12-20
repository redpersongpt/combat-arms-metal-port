# native/ — Combat Arms macOS arm64 native port (Aşama 0, 1 ve 3)

Plan: `../NATIVE_PORT.md`. Kaynak ağacı (`../Source/...`) **salt okunur**; hiçbir orijinal dosya
değiştirilmez.

## Açılış ve yükleme ekranı

Kaynaklar ayrı yükleme iş parçacığında hazırlanırken ana iş parçacığı Combat Arms logosunu ve
49 karelik koşan karakteri çizer, klavye olaylarını işler. Space karakteri zıplatır.
`CA_THREADED_INIT=0` yalnız tanılama için eski, seri açılış yolunu seçer.
`sh tests/autotest/e2e/run.sh loading` animasyonu, kısa Space basışlarını ve logonun görünmesini denetler.

Shader önbellekleri aynı D9M2 biçimindeyse `python3 package/merge_shader_keys.py OUTPUT INPUT...`
ile birleştirilebilir. Paket tohumu `package/d3d9m_keys.bin`; farklı haritalarda ilk kez gereken
pipeline'ların oyun başlamadan hazırlanmasını sağlar.

## Derleme / test

```sh
cd native            # yollar göreli (depo yolunda boşluk var), make buradan çalıştırılır
make -j8             # build/lib/*.a (Aşama 1 kütüphaneleri + motor: libeng_*.a) ve
                     # build/bin/ca_engine_headless
make test            # build/bin/test_* derlenir ve çalıştırılır
make engine-test     # headless motoru oyun kurulumuna karşı çalıştırır (CA_GAME_ROOT=... ile değişir)
make sound-test      # motorun ses sistemi native arka uçla: offline render + analiz, sonra varsayılan cihazda çalma
make sound-test-offline  # yalnız offline render + analiz (ses cihazı gerekmez)
make ENGINE_RENDERER=d3d engine-window   # Aşama 5: motorun D3D renderer'ı d3d9metal üzerinde (aşağıya bak)
make ENGINE_RENDERER=d3d client          # native istemci build/bin/CombatArms (+ client-test, input-test)
make rezmgr          # tek kütüphane (eng_kernel, eng_client, ... da olur)
make DEBUG=1         # -O0 + _DEBUG (ASSERT'ler açık)
make clean           # derleme bayrakları değişince (make bayrakları izlemez) de gerekir
```

Araçlar: Apple clang 21, GNU make 3.81, `iconv`, `patch` (hepsi sistemde var).
Test verisi: `../MacPort/Client/Game/ATTRIBUTES.rez`, `../MacPort/Client/Profiles/player.txt`.

| Test | Ne doğruluyor |
|---|---|
| `test_win32` | compat Win32 çekirdek nesneleri: olaylar (auto/manual), mutex (özyinelemeli, sahipli), semafor, `_beginthreadex`/`CreateThread` (CREATE_SUSPENDED), `WaitForMultipleObjects` (all/any, zaman aşımı), TLS, .ini okuma/yazma, `CreateFile/ReadFile`, `FindFirstFile`, kod sayfası dönüşümü, `_controlfp_s`, Winsock adları, mesaj kuyruğu (55 kontrol) |
| `test_wcrt16` | `sizeof(wchar_t)==2`, wcslen/swprintf'in bizim imajımızdan geldiği (dladdr), MSVC `%s/%S` anlamı, `*_s` taşma davranışı, UTF-8↔UTF-16, `std::wstring`, CString, hash_map, zaman/kilit/Interlocked (147 kontrol) |
| `test_rez` | native rezmgr ile ATTRIBUTES.rez açılır, 99 kayıt listelenir, STRINGLIST.TXT okunup TwoFish ile çözülür |
| `test_butemgr` | GAMEROOM.TXT (TwoFish, COMBAT_CRYPT_KEY.h): `[Mode18] Key=SCOP`, `[Map18] Key=CabinFever`; player.txt (Blowfish "seungho"): `[Display] ScreenWidth=1280` |
| (make test) | Hiçbir `basic_string<wchar_t>` sembolünün libc++.dylib'den alınmadığı (`nm -m`) |

## Dizinler

- `Makefile`, `mk/config.mk` (bayraklar), `mk/rules.mk` (şablonlar), `mk/libs.mk` (kütüphaneler,
  include yolları vcxproj'lardan), `mk/tests.mk`, `mk/stage.sh`.
- `compat/` — Windows uyumluluk katmanı (tüm port için):
  - `ltcompat.h` her LithTech TU'suna `-include` edilir → `win32types.h` + `wcrt16.h` + `crt_compat.h`.
  - `win32types.h`: BYTE/WORD/DWORD(=uint32)/LONG(=int32)/…/INT_PTR, HANDLE/HWND (opak işaretçi),
    RECT/POINT/GUID/LARGE_INTEGER/FILETIME/SYSTEMTIME, çağrı kuralları, `_countof`, MAKELONG…
    LithTech'in `#ifndef DWORD typedef unsigned long DWORD` korumaları için tipler ayrıca
    kendine-referanslı makro olarak tanımlı (`#define DWORD DWORD`).
  - `wcrt16.h/.cpp`: 16-bit wchar_t CRT (aşağıya bak). `wstring16.cpp`: `std::wstring` yeniden örnekleme.
  - `crt_compat.h/.cpp`: `_stricmp`, `_itoa`, `_snprintf`, `strcpy_s/…/sprintf_s/sscanf_s`,
    `fopen_s`, `_splitpath/_makepath/_fullpath`, `_findfirst` (dirent+fnmatch, `*.*` = hepsi),
    `_access/_mkdir`, Get/SetFileAttributes, GetTickCount/QPC (mach_absolute_time)/Sleep,
    CRITICAL_SECTION (özyinelemeli pthread mutex), Interlocked* (atomics), OutputDebugString,
    MessageBox (stderr), GetLastError, ZeroMemory…, `_mm_pause` (arm64 `yield`).
  - `atlstr_shim.h` (CStringA/W, std::basic_string tabanlı; `Format` variadic şablon olduğu için
    CString argümanları güvenle geçer), `atltypes_shim.h` (CPoint/CSize/CRect).
  - `include/`: `windows.h tchar.h io.h dos.h conio.h malloc.h new.h hash_map hash_set atlstr.h
    atltypes.h winsock2.h…` sahte sistem başlıkları (hepsi ltcompat.h'ye yönlenir).
    `hash_map/hash_set`: MSVC'nin tek-traits (hash + less) arayüzü → `std::unordered_*` adaptörü.
  - `msvc_ver.h`: sadece C++'ta `_MSC_VER=1600` (önce tüm std başlıkları dahil edilir). ButeMgr ve
    CryptMgr'ın tek derlenebilir yolu `#if _MSC_VER >= 1300` dalı.
  - `ltsdk_platform.h`: ENGINE/sdk/inc başlıkları `_WIN32` ile `sys/win/winoptim.h` ve
    `MODULE_EXPORT` seçiyor; `_WIN32` tanımlanamadığı için bunları burası sağlar.
- `patches/<kaynak ağacına göre yol>.patch` (ör. `patches/ENGINE/sdk/inc/ltbasetypes.h.patch`) —
  kaçınılmaz kaynak değişiklikleri (LF, unified diff). Yamalı/transcode edilen dizinler
  `build/src-utf8/<göreli yol>` altına kopyalanır (CRLF→LF, UTF-16→UTF-8 her zaman, CP949→UTF-8 sadece
  `TRANSCODE_CP949` listesindekiler) ve oradan derlenir. Motorun tüm ağacı (ENGINE/runtime, sdk/inc,
  LIBS/Common, snappy, …) böyle kopyalanır; böylece bir başlığa yapılan yama her modülde görünür.
  **Yama akışı:** `build/src-utf8/...` kopyasını düzenle (elle ya da `python3 mk/sp.py YOL 'eski' 'yeni'`),
  sonra `mk/mkpatch.sh YOL` yamayı üretir; `mk/mkpatch.sh --all` tüm düzenlenmiş kopyaları tarar.
  Her kopya yalnızca kendi yamasına bağımlıdır (yama değişince sadece o dosya yeniden kopyalanır).
- `engine/` — Aşama 3 motor portu (aşağıya bak): `engine/sys/mac/` platform katmanı,
  `engine/sys/mac/d3dshim/` sadece-tip D3D9 alt kümesi, `engine/tools/ca_engine_headless.cpp`.

## Global kararlar

- `-arch arm64 -std=gnu++17 -fshort-wchar -fsigned-char -fno-strict-aliasing -fms-extensions`.
  `-fms-extensions` şart: `__int64`, `__forceinline` ve en önemlisi `#include "..\..\SHARED\x.h"`
  ters bölü yolları. `-fms-compatibility` kullanılamıyor (SDK başlıklarını bozuyor).
- `_WINDOWS` tanımlı; `_WIN32/WIN32/_MSC_VER` **tanımsız** (libc++/SDK bunlara bakıyor).
- SDK kullanan kod (`ltmem`, `rezmgr`, ileride motor): `-fdelayed-template-parsing` (MSVC'nin
  tembel şablon denetimi: `ltvector.h`'de sonradan tanımlı `LTMatrix`, `ltrect.h`'de `TVector2`).

## wchar_t kararı

Her şey `-fshort-wchar` ile derlenir: `wchar_t` = 2 bayt (UTF-16), Windows ile aynı. WCHAR alanlı
paketler/dosyalar bayt-uyumlu kalır, `L"..."` değişmeden çalışır. Sonuçları:

- libSystem'in geniş fonksiyonları 4 bayt varsayar → `wcrt16.cpp` aynı isimlerle (wcslen, wcscpy,
  swprintf, wcstol, wcstod, wmem*, mbstowcs/wcstombs, wprintf…) 16-bit sürümler tanımlar; statik
  kütüphanemiz libSystem'den önce bağlandığı için imajlarımız bunlara bağlanır (testte dladdr ile
  doğrulanır). `-fno-builtin` ile derlenir (optimizer döngüyü kendine çağrıya çevirmesin).
- Apple'ın `_wchar.h`'si C (C++ değil) + `-fshort-wchar` derlemesinde tüm geniş fonksiyonları
  `#pragma GCC poison` ediyor → geniş string kullanan kod C++ olmalı.
- libc++.dylib `basic_string<wchar_t>`'ı 4 baytlık `extern template` olarak taşıyor →
  `wstring16.cpp` 2 baytlık açık örneklemeyi kütüphanemize koyar, sembolleri
  `-Wl,-unexported_symbol` ile dışa açılmaz (dyld birleştirmesin). `make test` bunu `nm` ile kontrol eder.
- Printf anlamı MSVC: geniş formatta `%s`=wchar_t*, `%S`=char*; `%ld` 32-bit okunur (MSVC long);
  `%I64d` desteklenir. Dar↔geniş dönüşüm UTF-8.
- Kullanılamayanlar (libc++.dylib'de 4 bayt derlenmiş): geniş iostream (`wstringstream`,
  `wofstream`…), `std::locale` geniş facet'leri, `std::to_wstring`. `swscanf`, `fputws`, `mbrtowc`…
  için `diagnose_if` uyarısı (`-Wuser-defined-warnings`) verilir.
- ObjC/Cocoa dosyalarına `ltcompat.h` force-include edilmemeli (`BOOL` çakışır).

## Aşama 3: motor çekirdeği (headless)

### Durum

Motorun D3D renderer, ses sürücüsü, video ve girdi dışındaki tamamı arm64'te derleniyor,
`ca_engine_headless` bağlanıyor ve oyun kaynaklarını yüklüyor. `make engine-test` çıktısı:

```
[console] would load CShell (CShell.dylib) - skipped by the host
ClientMgr::Init returned 29 (LT_MISSINGSHELLDLL: stopped before CShell, as intended) after 59 ms
CHECK clientmgr    OK   Init ran up to dsi_InitClientShellDE
CHECK restrees     OK   105/105 opened by df_OpenTree (1 directory, 104 .rez)
CHECK autoexec     OK   ScreenWidth=1280 ScreenHeight=800
CHECK render       OK   null renderer init 0, mode 1280x800
CHECK dtx          OK   UI_SCR_LOADING\LOGIN\TITLE.DTX: 65700 bytes, 512x32, 1 mips, BPP ident 3, version -5
CHECK ltb          OK   CHARS_M_HAND\CM_HND_BRAVOTEAM_KI.LTB: 2 pieces, 43 nodes, 0 sockets, 1 anims, ...
CHECK udp          OK   bound 127.0.0.1:63899, loopback packet received (75 bits: 5A C0FFEE42 5 1.5)
ENGINE TEST PASSED (9 checks)
```

`ca_engine_headless`, WinMain/RunClientApp/StartClient (kernel/src/sys/win/client.cpp) sırasını
izler: komut satırı (`ICommandLineArgs`), `CA_LanguageLocale`, `dsi_Init`, `ModelManager::Init`,
`cm_Init`, client.cpp:623-781'deki 105 kaynak ağacı (`Game` + `Game\*.rez` + `engine.rez`) ve
`autoexec.cfg` ile `CClientMgr::Init`. Init, `dsi_InitClientShellDE`'de "would load CShell" yazıp
`LT_MISSINGSHELLDLL` ile durur (native CShell henüz yok). Program sonra Init'in devamını kendisi
yapar ve sınar: konsol komutları + autoexec.cfg değişkenleri, null renderer (`r_InitRender`),
dosya yöneticisinden DTX (`dtx_Create`), motorun model yükleyicisiyle LTB (`CClientMgr::LoadModel`),
UDP soketi (`udp_BindToPort`) ve motorun bit-paket sınıflarıyla loopback datagram.
Oyun kökü varsayılan `../MacPort/Client`; `--game DIR`, `--dtx AD`, `--ltb AD`, `--quiet`.

### Modüller (EXE_Engine.vcxproj'a göre derlenen / dışarıda kalan)

| Kütüphane | Derlenen | Dışarıda (neden) |
|---|---|---|
| `eng_shared` | 51: shared/src 42 + sdk/inc 4 + controlfilemgr + LIBS/Common 3 + dstreamopenqueuemgr | `HttpPost.cpp`, `CA_HttpUploader.cpp` (WinInet raporlama) |
| `eng_kernel` | 23/50: debugging, icommandlineargs, bindmgr, interface_helpers, render, streamsim, stringmgr, load_pcx, … + mem 2 + net 9 (udpdriver dahil) | 9 dosya `engine/sys/mac`'e taşındı (client, dsys_interface, de_file, lthread, ltthread, counter, timemgr, systeminfo, ltlibraryloader); 13 stub (input, InputSim, videomgr, binkvideomgrimpl, ltrendermgr_impl, GDI metin/font 7 dosya, lt_cursor_impl); 5 düşürüldü (XignCode, EAC, eTracer, DebugManager, UrlMon indirici) |
| `eng_client` | 39/39 | — |
| `eng_server` | 24/24 | — |
| `eng_model` | 9/9 (`sys/d3d/d3d_model_load.cpp` renderer'dan bağımsız) | — |
| `eng_world` | 13/13 | — |
| `eng_sound` | 5/5 | Miles çağrıları `sys/mac/mss.h` → `native/sound` (CoreAudio; `ENGINE_SOUND=null` → `sound_null.cpp`) |
| `eng_ui` | 9/10 | `sys/d3d/cuidebug.cpp` |
| `eng_physics` | 18/18 (Lib_Physics; motora bağlanmaz) | — |
| `eng_nullrender` | `render_a/src/sys/nulldib/nullrender.cpp` | render_b `d3ddrawprim`, `d3dtexinterface`, render_a'nın tamamı (Aşama 5) |
| `eng_snappy` | snappy 1.1.2 (3 dosya; UDP paket sıkıştırması) | protobuf gerekmedi: `NetStatistics.cpp` EXE_Engine'de yok, kullanılan `NetStatisticsAboutUpdatePacket.h` düz struct |
| `eng_sysmac` | `engine/sys/mac/*.cpp` (17) | — |

Bayraklar: Release_BR (`__BR VERSION_BR NOT_CHECK_MODULE_INTEGRITY …`, `_FINAL` yok →
autoexec.cfg okunur) + `DE_CLIENT_COMPILE DE_LOCAL_SERVERBIND DIRECTENGINE_COMPILE __D3D __D3DREND`.
`__D3D` açık tutuldu: RenderStruct ve doku/model yolları render_a'nın beklediği gibi kalsın.
D3D9 başlıkları: `native/d3d9metal` varsa onun API'si (`d3d9m*.h`; `<d3d9.h>`/`<d3dx9.h>` kabukları
`engine/sys/mac/d3d9m_shell/`'de) — motor ABI'si şimdiden Metal katmanıyla aynı (`IDirect3DDevice9` =
`D3D9MDevice`). Yoksa `engine/sys/mac/d3dshim/` (sadece tipler). İkisi de derlenip `engine-test`'i
geçiyor (`make D3D_INC=-Iengine/sys/mac/d3dshim`). Renderer seçimi `ENGINE_RENDERER` (şimdilik
`null`): null iken motor `-DDE_HEADLESS_CLIENT` ile derlenir — LithTech'in kendi anahtarı
(winconsole_impl.cpp'de D3D çağrılarını kapatıyordu); port birkaç başka doğrudan cihaz çağrısını da
bununla kapatır (clientshell.cpp, winclientde_impl.cpp, client_modelmanip.cpp, clientmgr.cpp,
clientde_impl.cpp, interface_linkage.cpp).

### `engine/sys/mac` — platform katmanı

Yönlendirici başlıklar (`dsys.h`, `systhread.h`, `syslthread.h`, `syscounter.h`, `systimer.h`,
`sysfile.h`, `syssocket.h`, `sysudpdriver.h`, `sysinput.h`, `sysvideo.h`, … — 17 yama) `__APPLE__`'da
ya taşınabilir `sys/win` başlığını ya da `sys/mac/…`'i seçer. `engine/sys/mac` ayrıca include
yolunun başında olduğundan aynı adlı başlıkları gölgeler (`winsync.h`, `lthread.h`, `mss.h`, …).

| Dosya | Windows karşılığı | Not |
|---|---|---|
| `de_file.cpp` | kernel/io/src/sys/win/de_file.cpp | dizin + .rez ağaçları; `\` → `/`; `_findfirst` handle'ı `intptr_t` |
| `dsys_interface.cpp` | kernel/src/sys/win/dsys_interface.cpp | COM/ltmsg.dll yok (İngilizce hata tablosu); konsol çıktısı stdout'a da yazılır; oyun modülleri .rez'den temp dosyaya **kopyalanmaz**: `CShell.dylib`/`Object.dylib`/`ClientFx.dylib` dizin ağacında aranır; `g_bMacSkipClientShell` |
| `ltthread.h/.cpp`, `lthread.h/.cpp` | kernel/src/sys/win/ltthread*, lthread* | pthread; orijinaldeki `uint32` içinde HANDLE saklama (64-bit kesme) düzeltildi |
| `winsync.h` | shared/src/sys/win/winsync.h | CRITICAL_SECTION + compat olayları |
| `counter.cpp`, `timemgr.cpp`, `systeminfo.cpp` | aynı adlar | `CLOCK_UPTIME_RAW` ns, sysctl |
| `ltlibraryloader.cpp` | kernel/src/sys/win/ltlibraryloader.cpp | `dlopen(RTLD_NOW|RTLD_LOCAL)`/`dlsym`; `X.dll/.lto/.fxd` → `X.dylib` de denenir. `bindmgr.cpp` (SetMasterDatabase bağlama) değişmeden derlenir |
| `socket.h` | kernel/net/src/sys/win/socket.h | compat `winsock2.h` (BSD soketler; `WSAE*` = errno). udpdriver.cpp/UDPDriverInternals.cpp/UDPSession.cpp yamalı orijinaller (`S_un` → `s_addr`, IPHlpApi → `getifaddrs`) |
| `client_mac.cpp/.h` | client.cpp globalleri | `g_ClientGlob`, `g_IsHeadlessClient`, … |
| `nullrender_mac.cpp` | — | null renderer'ın boş bıraktığı RenderStruct girdilerini nötr no-op'larla doldurur; `GetTextureDDFormat2` DTX biçimini aynen bildirir (cihazsız `dtx_Create`) |
| `render_link_null.cpp` | render_a sembolleri | sadece headless: renderer konsol değişkenleri, `LTVertex/PixelShaderMgr`, `d3d_SetGamma`, … (render_a bağlanınca silinir) |
| `input_null.cpp` | input.cpp (DirectInput 8) | tam `InputMgr`, cihaz yok; bağlamalar saklanır. **TODO: Cocoa** |
| `video_null.cpp` | videomgr.cpp + Bink | `CreateVideoMgr` → NULL (Windows'ta Bink açılamazsa olan). **TODO** |
| `mss.h`, `sound_null.cpp` | Miles (mss32.dll) | motorun doğrudan çağırdığı `AIL_*` alt kümesi; gerçeklemesi `native/sound` (aşağıda "Ses"). `sound_null.cpp` yalnız `ENGINE_SOUND=null` ile derlenir (no-op, ses kapalı) |
| `text_null.cpp`, `misc_null.cpp` | GDI metin, UrlMon | `tmgr_Init/Term`, `CA_CreateURLDownloader` → NULL. **TODO: CoreText** |
| `wire_layout.cpp` | — | ağ/dosya yapılarının Windows x86 boyut/offset `static_assert`'leri |
| `d3d9m_shell/` | d3d9.h, d3d9types.h, d3dx9.h | native/d3d9metal başlıklarına yönlendirir (varsayılan) |
| `d3dshim/` | d3d9.h, d3d9types.h, d3dx9.h | d3d9metal yoksa: sadece tipler (SDK adları/değerleri; arayüzler eksik struct) |

compat'a eklenenler (tüm port için): `win32_kernel.h/.cpp` (olay/mutex/semafor/thread kernel
nesneleri, `WaitForMultipleObjects`, TLS, dlopen tabanlı `LoadLibrary`, dizin/temp dosya,
`FindFirstFile`, .ini, kod sayfaları (ACP = UTF-8), sürüm/sistem bilgisi, `_controlfp_s`),
`win32_user.h/.cpp` (dosya handle'ları, `VirtualAlloc`, heap, `FormatMessage`, iş parçacığı mesaj
kuyruğu, user32/gdi32/winmm tipleri + başarısız dönen stub'lar), `intrin.h`, `strsafe.h`,
genişletilmiş `winsock2.h`, `hash_map` ayırıcı rebind'i, `Interlocked*(long*)` aşırı yüklemeleri.

### 64-bit ve tel (wire) düzeltmeleri

Tüm C/C++ kodu `-Werror=pointer-to-int-cast -Werror=void-pointer-to-int-cast
-Werror=int-to-pointer-cast` ile derlenir. Satırlar `build/src-utf8` kopyasına göredir:

- `ENGINE/sdk/inc/ltbasetypes.h:133` `_LTGUID::a` `size_t` → `uint32` (24 → 16 bayt; `_LTGUID_64`
  union'ı ve bağlantıdaki `WriteType(m_guidApp)` doğru) + `static_assert`.
- `kernel/net/src/sys/win/udpdriver.cpp:106,111,116,837` `uint32` sayaçlar `(volatile long*)` ile
  `_Interlocked*`'a veriliyordu (LP64'te 8 bayt yazar) → `LONG*`.
- `kernel/src/sys/win/lthread.h:120,177` HANDLE'lar `uint32` üyelerde (`ToHandle`) → `sys/mac/lthread.h`.
- `shared/src/concommand.h:109` `ConsoleState::Alloc` `uint32` → `size_t`; `shared/src/dhashtable.cpp:5`
  `extern void* dalloc(uint32)` (LP64'te başka bir fonksiyon) → `size_t`.
- `sound/src/soundinstance.cpp:78-155,282-285`, `soundmgr.cpp:802,985`, `client/src/shellnet.cpp:1589`:
  sunucu seslerinde 16-bit nesne kimliği `HLTSOUND` işaretçisinde taşınıyor → `(uintptr_t)` üzerinden.
- `LIBS/stdlith/l_allocator.cpp:129` hizalama `(uint32)pRet` → `uintptr_t`.
- `engine/sys/mac/de_file.cpp`: `_findfirst` handle'ı `long` → `intptr_t`, `time_t` 4 bayt `memcpy` → açık dönüşüm.
- Tel/dosya düzeni: `engine/sys/mac/wire_layout.cpp` — `LTGUID`=16, `LTRotation`=16, `LTVector`=12,
  `SkyDef`=48, `HPOLY`=8 (WriteType ile ham giden tipler), `wchar_t`=2, little endian; `DtxHeader`=164,
  `SectionHeader`=32, `LTB_Header`=20 (+ offset'ler). LithTech mesajları bit akışı (`CPacket_Write`,
  32-bit kelimeler) olduğundan diğer alanlar türden bağımsız. Oyun protokolü yapıları (lobby
  paketleri, `ILTMessage::WriteType` ile giden oyun struct'ları) Aşama 4'te aynı yolla kontrol edilmeli.

### Kalanlar / sonraki adımlar

- **Aşama 4 (oyun modülleri):** ClientFx → Object → CShell'i `.dylib` olarak derlemek
  (`SetMasterDatabase` vb. `MODULE_EXPORT` = `visibility("default")`); oyun klasörüne `CShell.dylib`
  koyup `ca_engine_headless`'te `g_bMacSkipClientShell = false` → `dsi_InitClientShellDE` bunu
  `bm_BindModule` ile yükler. Oyun kodu için gereken: `ILTCursor` (lt_cursor_impl), `ILTTexInterface`
  (render_b d3dtexinterface), `ILTDrawPrim`, font yöneticisi (GDI → CoreText), oyun tarafı
  `#pragma pack` lobby struct'ları için boyut `static_assert`'leri, `std::auto_ptr`/`mem_fun` (libc++ 21'de
  tamamen yok — yamayla `unique_ptr`/`mem_fn`), SEH (`__try`), `GetModuleHandle`/PE başlığı okuyan
  anti-cheat kodu.
- ~~**Metal renderer bağlantısı**~~ → yapıldı (Aşama 5 bölümüne bak). Eski not: `ENGINE_RENDERER=d3d`
  modu — render_a (+ render_b `d3ddrawprim`, `d3dtexinterface`) yeni `eng_render` modülü olarak
  (aynı staging/yama düzeni; `FixedPoint.h` yaması hazır), `libd3d9metal.a` bağlanır,
  `DE_HEADLESS_CLIENT` kalkar, `eng_nullrender` + `render_link_null.cpp` çıkar,
  `ltrendermgr_impl.cpp` geri eklenir, `g_IsHeadlessClient=false` → `CreateRenderObject` gerçek
  CD3DSkelMesh/RigidMesh üretir. Pencere: Cocoa NSWindow + CAMetalLayer → `RenderStructInit::m_hWnd`;
  render_a'nın `d3d_init`'i `D3D9MCreateDevice`'a bağlanır.
- Girdi (Cocoa NSEvent → `InputMgr`), ~~ses~~ (yapıldı: "Ses" bölümü), Bink video,
  GDI metin (CoreText: text_mgr, string_texture_mgr, system_font, cuivectorfont), `lt_cursor_impl`.
- Windows'ta olup burada olmayanlar: model paylaşımlı belleği (CreateFileMapping; varsayılan kapalı),
  `CA_URLDownloader`, crash/HTTP raporlama, XignCode/EAC/WinLicense.
- `ClientMgr` tam kapatma (`Term`) CShell olmadan denenmedi; test programı `_exit` ile çıkar.
- Uyarılar (bilinçli bırakıldı): `render.h`'deki `R_OK` (renderer sonucu) `unistd.h`'nin `R_OK`'unu
  yeniden tanımlıyor — motor çekirdeğinde `access(…, R_OK)` yok; render_a eklenince dikkat.

## Aşama 5: motorun kendi renderer'ı (`ENGINE_RENDERER=d3d`)

```sh
make ENGINE_RENDERER=d3d engine-window          # render_a+render_b+d3d9metal ile motor, ekran görüntüsü + FPS
make ENGINE_RENDERER=d3d engine-window CA_WINDOW_ARGS=--window   # görünür Cocoa penceresinde
./build/bin/ca_engine_window --window --frames 600                # elle; --ltb/--skin/--dtx/--bg/--logo/--font
```

İki varyant yan yana derlenir (`make clean` gerekmez): `null` (varsayılan, Aşama 3, `engine-test`)
→ `build/obj/eng`, `build/lib`; `d3d` → `build/obj/eng-d3d`, `build/obj/engmac-d3d`, `build/lib/d3d`.
d3d modunda `DE_HEADLESS_CLIENT` tanımsızdır; motorun D3D çağrıları (clientmgr, winconsole_impl…)
derlenir, `eng_nullrender`/`render_link_null.cpp`/`nullrender_mac.cpp`/`text_null.cpp` çıkar,
`eng_render` (render_a'nın 77 dosyası, LIB_D3DRender.vcxproj + render_b `d3ddrawprim`,
`d3dtexinterface`) ve `eng_d3d9metal` (`d3d9metal/src/*` bu ağaçta derlenir; Phase 5b efektleri
dahil) bağlanır, kernel'e `ltrendermgr_impl`, GDI metin dosyaları (`text_mgr`, `dib_dc_mgr`,
`font_res_mgr`, `string_texture_mgr`, `sys_font_mgr`, `system_font`) ve `lt_cursor_impl` eklenir.
Her motor TU'suna `engine/sys/mac/render/render_mac.h` force-include edilir.

`make ENGINE_RENDERER=d3d engine-window` çıktısı (offscreen, M2 Pro):

```
CHECK render       OK   render_a init 0 in 21 ms, mode 1280x800, device d3d9metal, "Apple M2 Pro (Metal)"
CHECK texture      OK   UI_SCR_LOADING\LOGIN\TITLE.DTX 512x32, UI_SCR_COMMON\BACKGROUND\BG_START.DTX 64x64, ...LOGO.DTX 256x256
CHECK model        OK   GUNS_M_HH\HH_AR_M4A1_SH.LTB skin GUNS_T_HH\HH_M4A1.DTX: client object created
CHECK font         OK   FONTS\ARIAL.TTF "Arial" 32pt: font ok, poly string ok
CHECK cursor       OK   ILTCursor load 0, hardware mode 0, set 0
CHECK screenshot   OK   build/engine-window.png: 1001189 non-black pixels, 362 colours
FPS 1477.8 (300 frames in 203 ms, offscreen)          (pencerede: 120 FPS, vsync)
```

`ca_engine_window` (`engine/tools/ca_engine_window.cpp`): `ca_engine_headless` sırasıyla açılır
(`g_IsHeadlessClient = false`, `g_ClientGlob.m_hMainWnd` = Cocoa penceresi), CShell'e kadar
`CClientMgr::Init`, sonra `windowed 1`, 1280x800 ile `StartRenderFromGlobals` → `r_InitRender` →
render_a `d3d_Init` → `CD3D_Shell` (Direct3DCreate9, mod listesi: 1280x800 pencere modu geçerli) →
`IDirect3D9::CreateDevice` (= `D3D9MCreateDevice`, pencerenin CAMetalLayer'ı ya da offscreen).
Kare: `ILTClient::ClearScreen/Start3D`, `ILTDrawPrim` (BeginDrawPrim; DTX dokulu dörtgenler,
Gouraud şerit, `CUIPolyString::Render`), `ILTClient::RenderObjects` (kamera + `OT_MODEL` istemci
nesnesi, render_a'nın model yolu: `CD3DRigidMesh`/`CD3DSkelMesh`, render style), `End3D`,
`FlipScreen`. Ekran görüntüsü: `GetRenderTarget` → `GetRenderTargetData` → PNG (ImageIO).

| Dosya | İçerik |
|---|---|
| `engine/sys/mac/window_mac.mm/.h` | NSWindow + CAMetalLayer'lı görünüm (ya da offscreen pencere nesnesi = HWND), `ltmac_PrepareRenderWindow` (pencere/tam ekran = kenarlıksız ekran boyu pencere, `drawableSize`, `D3D9MSetPresentationLayer`), olay pompası, PNG yazımı (`image_mac.h`), NSCursor |
| `engine/sys/mac/render/render_mac.h` | d3d modunda her TU'ya: `<d3d9.h>`, `IDirect3D9Ex` = `IDirect3D9`, DEVMODE/DISPLAY_DEVICE + `EnumDisplay*`/`ChangeDisplaySettings*` (masaüstü modu hiç değişmez; `display_mac.cpp`) |
| `engine/sys/mac/render/gdi_mac.h`, `gdi_coretext.cpp` | GDI metin alt kümesi CoreText üzerinde: bellek DC, 24/32 bpp DIB section, `CreateFont(Indirect)A/W` (LOGFONT yükseklik/ağırlık/italik; `AddFontResource(Ex)` ile kaydedilen oyun fontları ad/aile/PostScript adıyla, sonra sistem fontları, yedek: Korece → Apple SD Gothic Neo, diğer → Arial), `TextOutA/W` (CoreText ile 8-bit kapsama → DC renkleriyle DIB'e karıştırma), `GetTextExtentPoint32`, `GetTextMetrics`, `GetGlyphOutline(GGO_METRICS)`, `GetCharABCWidths`, `FillRect`, `Begin/EndPath`+`PathToRegion`+`GetRgnBox` (yalnız metin kutusu), `SetTextCharacterExtra`. Makrolarla yönlendirilir (compat stub'ları değişmez) |
| `engine/sys/mac/render/cursor_mac.h` | yalnız `lt_cursor_impl.cpp`'ye: `ShowCursor` (Win32 sayaç anlamı), `LoadImage(IMAGE_CURSOR)` → ok imleci, `SetCursor` → `[NSCursor set]` |
| `engine/sys/mac/render/atlbase.h` | `ATL::CComPtr` (render_a 3 dosya) |
| `engine/sys/mac/d3d9m_shell/` | + `d3d9caps.h`, `dxerr.h`, `d3dx9shader.h`, `d3dx9effect.h`, `d3dx9tex.h`, `d3dx9math.h`; `d3dx9.h` d3d modunda Phase 5b'nin `d3d9m_d3dx9.h`'sini (ID3DXEffect, D3DXAssembleShader, doku G/Ç) içerir |
| `engine/sys/mac/dsys_interface.cpp` | `GetOrCopyClientFile`: modül olmayan dosyalar (ör. `FONTS\ARIAL.TTF`) Windows'taki gibi: dizin ağacındaysa yerinde, .rez içindeyse geçici dosyaya kopyalanır |

Yamalar (`native port:` işaretli): render_a — `common_init.cpp` (DxDiag COM'u kapalı, pencere
yerleşimi `ltmac_PrepareRenderWindow`'a), `d3d_shell.cpp`/`d3d_device.cpp` (Direct3D9Ex yolu kapalı;
cihaz olayları CShell yokken `i_client_shell` NULL kontrolü), `d3d_draw.cpp` (GDI gamma rampası yerine
cihaz rampası), `d3dmeshrendobj_vertanim.cpp` (SSE yolu yalnız x86), `d3d_draw.h` + 5 dosya
(`(unsigned long*)` → `DWORD*`, LP64), `d3d_rendershader_base.h` (`typename`, `this->`, geçiciyi
const olmayan referansa bağlama), `d3d_renderblock.cpp`/`d3d_renderworld.cpp` (lvalue cast'ler;
`GenericColor*` orijinal hatası: texel baytı işaretçiye çevriliyordu), `rendertarget.h`,
`DynamicVBManager.h`, `d3d_rendershader_dynamiclight.h` (`struct IDirect3D*9;` ileri bildirimleri →
`<d3d9.h>`), `d3d_renderstyleinterface.cpp`, `drawmodel.cpp`, `d3d_texture.cpp`; render_b —
`d3ddrawprim.h/.cpp`, `d3dtexinterface.cpp`; kernel — `string_texture_mgr.h/.cpp` (compat
`hash_map` varsayılan ayırıcıyla), `system_font.cpp` (`_wcsupr`), `text_mgr.cpp` (`Rectangle`);
shared — `ltidtoobjecttable.h` (`typename`).

Atlanan / stub: HD/deferred yol (`ENGINE2`, `DREnable`) derlenmez; DxDiag sürücü/VRAM sorguları;
Direct3D9Ex; masaüstü çözünürlük değişimi ve GDI gamma rampası; cursor kaynakları (`.cur`, her ad →
ok imleci); `GetGlyphOutline` yalnız `GGO_METRICS`; `international_features.cpp` (IME/klavye
düzeni yerel ayarı, yalnız `client.cpp` kullanıyor). MSAA yok (d3d9metal yalnız NONE bildirir).

Kalanlar: ~~Cocoa girdi, `RunClientApp`/mesaj döngüsü~~ (yapıldı: "Native istemci" bölümü), pencere
boyutu değişince `Reset` (şimdilik katman ölçekler), CShell yüklenince oyun içi model ışıklandırması
(test modeli `FLAG_NOLIGHT` ile çizilir: dünya/ışık yok), `ILTTextureString` yolunun ekranda
denenmesi, pencere modunda sunulan karenin görsel doğrulaması (ekran kaydı izni yok; geri okuma
arka tampondan).

## Native istemci: Cocoa uygulaması, girdi, ana döngü (`make ENGINE_RENDERER=d3d client`)

```sh
make ENGINE_RENDERER=d3d client        # build/bin/CombatArms (arm64)
make ENGINE_RENDERER=d3d client-test   # offscreen: pencere + ana döngü + temiz kapanış (CShell'li/CShell'siz)
make ENGINE_RENDERER=d3d input-test    # sentetik NSEvent'ler -> Win32 mesajları + motorun InputMgr'ı (15 kontrol)
CA_GAME_DIR=/yol/Client build/bin/CombatArms -rez Engine.REZ -rez Game -windowtitle "Combat Arms" \
    -authip 1.2.3.4 -authport 10001 +windowed 1        # Engine.exe ile aynı komut satırı
```

`CombatArms` = Engine.exe'nin `WinMain`/`RunClientApp`/`StartClient`/`MainWndProc`'unun
(kernel/src/sys/win/client.cpp) macOS portu (`engine/sys/mac/app/client_app.cpp`,
`engine/tools/combatarms_main.cpp`). Oyun verisi `$CA_GAME_DIR` (varsayılan: depodaki
`MacPort/Client`), oyun modülleri `$CA_MODULE_DIR` (varsayılan: `native/build/game`, orada
`CShell.dylib` varsa; motor `cshell.dll` → `CShell.dylib`'i `bm_BindModule` = `dlopen` ile yükler).
Akış: komut satırı (`-rez`, `-windowtitle`, `-authip/-authport/-pcroom/-Ver/-UserId/-Passport...` →
`IClientShell::SetServerVar`, `-config`, `-workingdir`, `+cvar değer`) → `dsi_Init` → `ModelManager` →
`cm_Init` → ana pencere (Win32 pencere prosedürü `MainWndProc`, NSWindow üzerinde) → `CClientMgr::Init`
(105 kaynak ağacı + autoexec.cfg, CShell, renderer) → `InitializeResources` → döngü:
`CClientMgr::Update`, `CursorCenter`, `PeekMessage/DispatchMessage` → `WM_EXITGAME` → kapanış.
CShell yoksa "CShell not found" yazılır, renderer elle başlatılır ve aynı döngü temiz bir kare çizer
(pencere, girdi, kapanış yolları modüller olmadan da çalışır). Native seçenekler: `-offscreen`,
`-quitafter N`. Pencere kapatma / Cmd+Q → `WM_SYSCOMMAND(SC_CLOSE)` → `DefWindowProc` → `WM_CLOSE` →
`dsi_OnClientShutdown` → `WM_EXITGAME` (çıkış kodu 0). Cmd+Enter / Cmd+F / Option+Enter: kenarlıksız tam
ekran ↔ pencere (arka tampon boyu değişmez, katman ölçekler); pencere yeniden boyutlanabilir (en-boy
oranı sabit), Cmd+M simge durumu.

| Dosya | İçerik |
|---|---|
| `compat/win32_backend.h` (+ `win32_user.cpp`) | user32 arka uç arayüzü: compat'ın user32 fonksiyonları (`PeekMessage/PostMessage/SendMessage/DispatchMessage`, `Get/SetWindowLong(Ptr)`, `CallWindowProc`, `GetClientRect/ScreenToClient...`, `GetAsyncKeyState/GetKeyState`, `Get/SetCursorPos`, `ShowCursor`, `SetCapture`...) yürütülebilir dosyadaki `ltcompat_user32_backend`'e (`dlsym(RTLD_DEFAULT)`) yönlenir; böylece compat'ı statik bağlayan oyun dylib'leri (CShell'in `GWL_WNDPROC` alt sınıflaması, `WM_EXITGAME` gönderimi) aynı pencere/mesaj kuyruğunu kullanır. Arka uç yoksa eski stub davranışı. Eklendi: `GetWindowLongPtr/SetWindowLongPtr/CallWindowProc`, `GWL_WNDPROC` |
| `engine/sys/mac/app/user32_mac.cpp/.h` | arka uç: pencere prosedürleri, süreç geneli mesaj kuyruğu, VK tuş durumu, imleç; Cocoa olayları → `WM_KEYDOWN/UP` (VK + tarama kodu lParam), `WM_SYSKEYDOWN` (Option kısayolları), `WM_CHAR` (NSEvent metni, UTF-16; Türkçe-Q ş/ğ/ı... doğrudan, backspace 0x08, enter 0x0D), `WM_MOUSEMOVE/WM_xBUTTONDOWN/UP/DBLCLK/WM_MOUSEWHEEL` (istemci koordinatı = arka tampon pikseli), `WM_ACTIVATEAPP/WM_ACTIVATE/WM_SETFOCUS`, `WM_SIZE`, `WM_SYSCOMMAND(SC_CLOSE)`. mac tuş kodu → DIK + VK tablosu (F13/F14/F15 → PrtSc/ScrollLock/Pause, Help → Insert, Cmd → Win). **Göreli fare:** imleç gizliyken ve uygulama etkinken `SetCursorPos` (motorun `CursorCenter`'ı) fareyi kilitler (`CGAssociateMouseAndMouseCursorPosition(false)`, hareket delta olarak gelir), `GetCursorPos` sanal konumu döner; `SetCursorPos` 250 ms gelmezse ya da imleç gösterilince kilit kalkar ve imleç sanal konuma taşınır. Odak kaybı: basılı tuşlar bırakılır, DirectInput aygıtları "lost", kilit kalkar |
| `engine/sys/mac/app/dinput_mac.h/.cpp`, `macinput.h` | DirectInput 8 alt kümesi Cocoa olay akışı üzerinde; motorun kendi `InputMgr`'ı (kernel `input.cpp`, eylemler/bağlamalar/tetikleyiciler/aygıt izleme) değişmeden derlenir (`input_null.cpp` d3d modunda çıkar). Nesne kimlikleri Windows'la aynı, mevcut profiller çalışır: klavye tuşu örnek no = DIK tarama kodu (`Forward = "##17"` W), fare X/Y/Tekerlek = 0/1/2, düğmeler = 3.. (`Fire = " @##3@ "`). Arabellekli veri, `DIGDD_PEEK`, taşma, `GetDeviceState`, `DISCL_FOREGROUND` (odak yokken `Acquire` → `DIERR_OTHERAPPHASPRIO`) |
| `engine/sys/mac/window_mac.mm/.h` | + olay pompası olayları `ltmac_ev_*`'a yönlendirir (tuş olayları AppKit'e gitmez), etkinlik takibi, tam ekran geçişi, pencere/içerik dikdörtgenleri (sol üst kökenli ekran noktaları), fare kilidi/ışınlama, imleç sayacı, testler için sentetik `CGEvent` → `NSEvent` gönderimi |
| `engine/sys/mac/dsys_interface.cpp` | (değişmedi) `$CA_MODULE_DIR`'deki `CShell.dylib`'i bulur |

`make ENGINE_RENDERER=d3d input-test` (`engine/tools/ca_input_test.cpp`): pencere + `WM_CREATE/WM_ACTIVATEAPP`,
`GetClientRect`, InputMgr (profil biçiminde 7 bağlama), aygıt nesneleri (109 tuş, 11 fare nesnesi, W = 17,
Button 0 = 3), W basılı → `WM_KEYDOWN('W')` + `WM_CHAR('w')` + `Forward` eylemi + `GetAsyncKeyState`, bırakma,
Shift (`flagsChanged` → `VK_SHIFT`/`VK_LSHIFT`/`DIK_LSHIFT`), metin (U+015F, backspace, enter), fare
hareketi (`WM_MOUSEMOVE` (100,50) + DirectInput eksenleri), düğme 0 → `Fire`, tekerlek → `WM_MOUSEWHEEL` 240 +
`##z-axis` aralık eylemi, göreli fare, odak kaybı/geri gelişi, `SetWindowLongPtr(GWL_WNDPROC)` alt sınıflama
+ `CallWindowProc`, Cmd+Q → `WM_CLOSE`. Hem offscreen hem `--window` (`INPUT_TEST_ARGS=--window`) geçer.

Bilinen eksikler: IME (Korece/Çince bileşim) ve ölü tuşlar (´ + e → é) yok — metin NSEvent'in `characters`'ı
(IME'siz Unicode); `ClipCursor` uygulanmaz; joystick yok; ikinci ekran/çoklu monitör ve gerçek tam ekran
mod değişimi yok; CShell'li tam akış (yükleme ekranı iş parçacıkları `RenderLoadingAnim/CShellInitialize`
yerine `InitializeResources` ana iş parçacığında, Bink `RenderMovie` atlanır) CShell.dylib derlenince
denenecek; `CClientMgr::Term` yalnız CShell varken çağrılır.

## Ses: Miles API'si CoreAudio üzerinde (`native/sound`, `make sound-test`)

Motorun ses yöneticisi (`sound/src/soundmgr.cpp`, `soundinstance.cpp`, `CBGMManager`) Miles Sound
System 9'u **doğrudan** çağırır (EXE_Engine `mss32.lib`'e bağlanır; `iltsound.cpp`/ILTSoundSys motor
derlemesinde yok). Bu yüzden arka uç aynı arayüzün altına yazıldı: `engine/sys/mac/mss.h`'deki `AIL_*`
alt kümesi, kendi yazılım mikserimiz + CoreAudio çıkışı (`native/sound/src`, kendi bayraklarıyla
`build/lib/libltsound.a`; `mk/sound.mk`). Motor kodunda değişiklik yok (iki küçük yama aşağıda).

| Dosya | İçerik |
|---|---|
| `sound/src/snd_api.cpp` | Miles API'si: sürücüler (`AIL_open_digital_driver`; motor iki tane açar: efekt + BGM, hepsi tek çıkışa karışır), örnek tutamaçları (`HSAMPLE`; `DIG_MIXER_CHANNELS` sınırı, havuz), durum (`SMP_DONE/PLAYING/STOPPED/FREE`), ses/pan, `volume_levels`, döngü sayısı + döngü bloğu, çalma hızı (pitch), ms konumu, 3D konum/mesafe, dinleyici, rolloff, low-pass, dry seviyesi, akışlar; `ltmac_sound.h` (offline mod, istatistik) |
| `sound/src/snd_mixer.cpp` | 44.1 kHz stereo float mikser: doğrusal enterpolasyonla yeniden örnekleme, 2D balans pan yasası, 3D: Miles varsayılan düşümü `min/(min+rolloff*(d-min))`, max mesafe ötesi sessiz, dinleyici yön/yukarı vektörlerinden sabit güç pan (sol-el: sağ = yukarı × ön), arkadaki kaynaklar %25'e kadar kısık; blok içinde kazanç rampası, tek kutuplu low-pass |
| `sound/src/snd_decode.cpp` | `AIL_set_sample_file` görüntüleri: RIFF WAVE PCM 8/16/24/32/float (Miles gibi yerinde çalınır), IMA ADPCM (burada çözülür), WAVE içinde MP3 ve ham MP3 (`AIL_set_named_sample_file`; AudioToolbox); akış dosyaları ExtAudioFile ile (MP3/WAV/…), `Game\BGM\X.mp3` → `/`, büyük/küçük harf duyarsız yol çözümü |
| `sound/src/snd_stream.cpp` | `AIL_open_stream`: halka tampon (2 s), canlı modda akış iş parçacığı ~1 s önde çözer, offline modda render tam gerekeni eşzamanlı çözer; döngüler kesintisiz (dosya sonunda başa sarar) |
| `sound/src/snd_output.cpp` | CoreAudio DefaultOutput (AUHAL), giriş biçimi 44.1 kHz float stereo (cihaz hızına AU dönüştürür); son sürücü kapanınca cihaz kapanır |

Miles'a uyulan ayrıntılar (motor bunlara dayanıyor): `AIL_set_sample_file` örneği sıfırlar (ses 1,
pan 0.5, döngü 1, 2D, dosyanın hızı) — örnekler havuzlandığı için 3D/döngülü bir sesin durumu bir
sonrakine taşınmamalı; örnek `AIL_set_sample_3D_position` ile 3D olur; `CSoundMgr` rolloff'u 0 yapar
(mesafe sönümünü kendisi `Update3DSoundVolumePan` ile yapar, Miles'tan yalnız pan/max mesafe alır);
`AIL_stop_sample` → `SMP_STOPPED`, `AIL_resume_sample` kaldığı yerden.

Stub / yok: EAX ve oda tipleri (`AIL_room_type` = -1 → `IsSupportEAX2()` başarısız, motor filtreleri
hiç açmaz — EAX'siz Windows makinesindeki yol), master reverb ve örnek wet seviyeleri saklanır ama
işlenmez; Doppler, oklüzyon/obstrüksiyon (motor Miles'a geçmiyor). Motorun `m_fPitchShift`'i Windows'ta
da Miles'a verilmiyordu (pitch yalnız API düzeyinde: `AIL_set_sample_playback_rate`).
`CSoundInstance::SetVolume` 0..100'ü 0..1.27'ye çeviriyor (eski Miles 0..127 ölçeğinden kalma);
seviyeler 1.0'da kırpılır.

Yamalar: `sound/src/soundmgr.cpp` (`i_client_shell->OnPlaySound` CShell yokken NULL kontrolü),
`sound/src/soundbuffer.cpp` (`m_dwDuration` hiç atanmıyordu → `GetSoundDuration` çöp döndürüyordu;
veri parçasının ms uzunluğu).

`make sound-test` (`engine/tools/ca_sound_test.cpp`): motor `ca_engine_headless` gibi açılır,
`ILTClientSoundMgr::InitSound`, sonra zaman çizelgesi: 0 s 2D `UI_SND\DRAW.WAV` (22 kHz), 2 s 3D döngülü
`SND\BRUSH_WOOD\WATERLOOP_1S.WAV` 4 s'de dinleyicinin etrafında bir tur (`SetSoundPosition`, sonra
`KillSound`), 6.2 s `PlayBackgroundStream("Game\BGM\Map_Loading.mp3")`, sonra Miles API'siyle doğrudan
sentetik 1 kHz WAV: hız ×2, tam sol pan, döngü bloğu ×3. `--offline` çizelgeyi `build/sound-test.wav`'a
render eder, dosyayı geri okuyup analiz eder; `--live` varsayılan cihazda gerçek zamanlı çalar.

```
CHECK 2D-duration  OK   audible 0.000-1.455 s, file audible to 1.455 s (engine duration 1.458 s, file 1.458 s)
CHECK 2D-centre    OK   RMS L 0.1160 R 0.1160, peak 0.302
  3D balance (R-L)/(R+L), 100 ms windows: +0.97 +0.52 +0.09 -0.23 -0.75 -0.96 -0.50 -0.07 +0.24 +0.74
CHECK 3D-pan       OK   balance follows the source: corr 0.986 with cos(angle), right +0.97, front +0.01, left -1.00, behind -0.00
CHECK 3D-rear      OK   behind quieter than in front: RMS 0.0194 vs 0.0266
CHECK stream       OK   MP3 audible 6.215-8.163 s (16/16 windows), ends 1.963 s after start, stream 2.011 s
CHECK pitch        OK   playback rate x2: 2000.0 Hz (1 kHz tone), 0.2500 s (0.5 s tone)
CHECK pan          OK   pan 0: RMS L 0.3518 (sine 0.354), peak R 0.000000, 0.5000 s
CHECK loop-block   OK   loop block [0.1, 0.2) s x3: 0.7000 s (expected 0.700)
(live) CHECK device OK  "MacBook Pro Speakers": mixer produced 11.21 s of audio in 11.21 s wall time
```

## Aşama 4: oyun modülleri (`make game`, `mk/game.mk`)

```sh
make game          # build/game/ClientFx.dylib, Object.dylib, CShell.dylib (make ve engine-test de bağımlı)
make game-k        # make -k ile hepsi; mk/game_errors.sh hata özetini verir (her .o'nun yanında .log)
make clientfx | object | cshell
```

| Windows | Proje (VS2008 `.vcproj`, Release_BR) | Native |
|---|---|---|
| `ClientFx.fxd` | ClientFxDLL | `build/game/ClientFx.dylib` |
| `Object.lto` | Object_Client + ObjectShared_Client (lib) — istemci yapılandırması (`CLIENT_OBJECT`) | `build/game/Object.dylib` |
| `CShell.dll` | ClientShellDLL + ClientShellShared, GUIControls, DoobicClientInterface, NMWrapper (lib'ler) + çözüm bağımlılıkları UiLib (→ TinyXML), CAHashLib, CryptMgr | `build/game/CShell.dylib` |

Dylib adları motorun modül yükleyicisinin aradıklarıdır (`cshell.dll` → `CShell.dylib` ...). Motor
modülleri önce `$CA_MODULE_DIR`'de arar (`engine/sys/mac/dsys_interface.cpp`); `ca_engine_headless`
bunu `build/game` yapar, oyun kurulumuna dylib kopyalamak gerekmez.

**Dosya listeleri** `.vcproj`'lardan üretilir: `python3 mk/vcproj2mk.py > mk/game_srcs.mk` (kaynaklar,
include yolları, proje tanımları, PCH). Dışarıda bırakılanlar ve native yerine geçenler
`mk/game.mk`'de (`GAME_EXCLUDE_*`, `GAME_NATIVE_*`).

**Tanımlar.** `Release_BR.vsprops` → `Source/src/Shared/VSProperties/Contents_BR.vsprops` zinciri
(`mk/contents.mk`) motor ve oyun için ortak: bazıları motor ↔ oyun arayüzlerini değiştiriyor
(`_WINDOW_MODE` ve `_USE_EAC` → `IClientShell` vtable'ı, `_SinglePlay` → `NETFLAG_*`). Aşama 3
motoru bunlarsız derlenmişti (CShell'le vtable uyuşmazlığı olurdu) — düzeltildi. `_USE_EAC`
(EasyAntiCheat) iki tarafta da tanımsız. `WIN32` tanımsız (genel karar), `_MSC_VER=1600` oyun
kodunda tanımlı (`game/compat/game_compat.h`; oyunun tek tam dalları MSVC dalları).

**MSVC davranışının taklidi** (yama yerine derleme kuralı):
- PCH: `#include "stdafx.h"` MSVC'de her zaman projenin kendi PCH'ı demekti (başka projenin
  dizinindeki dosyalarda da). Projenin PCH başlığı `-include` edilir, `build/game-pch/stdafx.h` boş
  bir yedek (`-iquote`).
- `#include "..\..\..\..\..\Shared\X.h"` gibi kaynak ağacı dışına (`Source/src/Shared`) çıkan
  yollar `build/src-ext/_/_/_/_/_` "çapa" dizinleriyle çözülür; `Source/src/Shared` +
  `Tools/CAHash` `build/src-ext`'e stage edilir (yamaları `patches/_src/...`, `mkpatch.sh _src/X`).
- MSVC include zinciri araması: `Client_Lobby.h` → `Protocol_Base.h` (DoobicClientInterface dizini
  `-idirafter`).
- `game/compat/game_pre.h` her standart başlığı önceden içerir ve C++17 `std::byte`'ı başka adla
  bildirir (oyun `typedef unsigned char byte` + `using namespace std` kullanıyor).
- `-Wno-address-of-temporary`, `-Wno-invalid-token-paste` (MSVC'de zararsız kalıplar).
- CP949 geniş dize sabitli dosyalar UTF-8'e çevrilerek stage edilir (`mk/cp949_game.txt`).

**compat'a eklenenler** (genel, motor da görür): `win32_ime.h` (IMM32/Uniscribe/klavye düzeni/yerel
ayar/sürüm kaynağı — "IME yok" gibi davranır), `win32_shell.h/.cpp` (ShellExecute → başarısız,
registry → anahtar yok, IP yardımcı → veri yok, `PathFileExists`, `_mbs*`, `UuidCreate`, OLE tarih,
`CompareString`, saat/pano/süreç stub'ları, `GetDiskFreeSpaceEx`, `EnumDisplaySettings`
(CoreGraphics çalışma zamanında), `swscanf_s` (yalnız sayısal biçimler), `wsprintfW` ...),
`wsa_events.cpp` (WSAEventSelect modeli poll(2) üzerinde), `strsafe.h` StringCb*/Ex,
`lstrcpyn*`, `_ASSERT`, `GetLocaleInfo*`; shim başlıkları `imm.h dimm.h usp10.h winver.h shellapi.h
shlwapi.h iphlpapi.h iptypes.h mstcpip.h mbstring.h rpc.h lmerr.h oleauto.h atltrace.h unknwn.h
atlbase.h atlcom.h atlhost.h atltime.h (CTime/CTimeSpan) windowsx.h vfw.h zmouse.h dinput.h (DIK_*)`.
libc++ 21'in ayrı ayrı açılan C++17-öncesi özellikleri (`auto_ptr`, binder'lar, `unary_function`,
`random_shuffle`, `unexpected`) `mk/config.mk`'de.

**Stub / dışarıda kalan** (NATIVE_PORT.md karar 6):
| Parça | Nasıl |
|---|---|
| Nexon messenger (NMWrapper + NMClass_BR) | olduğu gibi derlenir, SDK'nın `_NM_DYNAMIC_LOAD` kipiyle; `nmcogame.dll` hiç yüklenmez, çağrılar başarısız döner |
| IE gömme (`WebBrowserCtr.cpp`, ATL) | `game/stubs/webbrowser_stub.cpp` (kontrol hiç kurulmaz); `ScreenXMLClan`'daki ATL modülü yamayla kapalı |
| YouTube yükleyici | `game/stubs/youtube_stub.cpp` |
| Bandicam (`bandicap.h`, `VideoCaptureMgr`) | olduğu gibi; `bdcap32.dll` yüklenmez. AVI listesi (`vfw.h`) boş |
| EasyAntiCheat | `_USE_EAC` tanımsız |
| XignCode / WinLicense / HackShield | Release_BR'de derlenmiyor (`NOT_CHECK_MODULE_INTEGRITY`, `DISABLE_SECURE_*`) |
| Vivox | `_USE_VOICECHAT` Release_BR'de tanımsız |
| `ParsexmlLib.lib` (kaynak yok) | `game/parsexml/parsexml_stub.cpp` (TinyXML, bağlama düzeyi) |
| IME | compat "IME yok" |
| DirectInput | yalnız `DIK_*` sabitleri gerekiyordu (`compat/include/dinput.h`) |
| HWID / sistem bilgisi | sabit değerler (disk seri no, işlemci) |

**64-bit.**
- GUI komut arayüzleri genişletildi: `GUICommandHandler` (GUIControls), `CUICommandHandler` (UiLib)
  ve oyundaki tüm `OnCommand`/`SendCommand` geçersiz kılmalarında iki parametre `uint32` →
  `uintptr_t` (219 dosya, `mk/widen_oncommand.py`); işaretçi geçiren çağrılar `(uintptr_t)`;
  `CScreenHost/CScreenMulti::HandleCallback` aynı. Motor arayüzü değişmedi.
- `MID_TRIGGER`: sunucu nesneleri arası mesaj komut dizesinin işaretçisini taşıyor
  (`Writeuint32((uint32)(size_t)p)` — sessizce kesiyordu) → `Writeuint64`/`Readuint64`
  (2 yazan, 8 okuyan + `ltengineobjects.cpp`).
- `IRowbind::Rowset` (lobi paketlerinde): Win32 düzeni {offset, pBuf, size} = 12 bayt korunur,
  işaretçi alanına kendine-göreli 32-bit uzaklık yazılır (`Protocol_Base.h`); alıcı zaten yalnız
  `offset_` kullanıyor, tel biçimi aynı.
- UI "user data" (`SetUserData((LPVOID)i)` / `(int)GetUserData()`) — tamsayı saklayan ~500 yer
  `intptr_t` üzerinden (`mk/fix_casts.py`; işaretçi→32 bit kesen her yer elle incelendi:
  `EquipListCtrl` `nUserData` gerçekten işaretçi taşıyordu → `intptr_t`).
- HUD nesne anahtarları `(uint32)hObject` → düşük 32 bit (bilinçli, yorumlu); bağlantı nonce'u
  `(uint32)this` aynı.
- Tel düzeni: `mk/wirelayout.py` lobi/auth/launch protokol başlıklarındaki 654 yapının boyutunu
  orijinal başlıkları `i686-pc-windows-msvc` için derleyerek ölçer ve
  `game/wire/wire_layout_game.cpp`'yi (`static_assert(sizeof(T) == Win32)`) üretir — 0 uyuşmazlık.

**Yama kalıpları** (hepsi `native port:` yorumlu): ileri bildirilen enum'lar (`enum X;`) → `: int`
(`mk/fix_fwd_enums.py`), `x##,` / `<##T##>` yapıştırmaları, bağımlı taban üyelerine `this->`,
geçici nesnenin const olmayan referansa bağlanması (çağrıda yerel kopya ya da const yönlendiren
aşırı yükleme), `CString` varargs (`(const char*)`), MSVC PCH öncesi çöp karakterler, `L''`,
`__try/__except(0)` → düz kod, x86 inline asm → C, `std::set` yineleyicisiyle yazma, BSD `fd_set`
(UDPPingManager), boş `GAME/Shared/unistd.h` sistem başlığını gölgeliyordu → `#include_next`.

**Durum / `make engine-test`.** 985 çeviri birimi (ClientFx 28, ClientShellShared 344, ClientShellDLL
178, ObjectShared_Client 295, Object_Client 66, GUIControls 25, DoobicClientInterface 11+1, NMWrapper
5, UiLib 23, TinyXML 4, CAHashLib 4, Parsexml 1) hatasız derleniyor, üç dylib bağlanıyor.
`ca_engine_headless` üç yeni kontrol yapar (`make engine-test` artık 12 kontrol ister):

```
CHECK cshell       OK   CShell.dylib bound by dsi_InitClientShellDE; ...
CHECK clientfx     OK   9/9 entry points, 19 effect types (ParticleSystem, Sprite, Null, LTBModel, ...)
CHECK object       OK   ObjectDLLSetup: version 1, 147 classes (WorldModelDebris, WorldModel, WeaponItem, ...)
ENGINE TEST PASSED (12 checks)
```

- `clientfx`: ClientFx.dylib, CShell'in `ClientFXDB`'si gibi motorun `bm_BindModule`'üyle
  (SetMasterDatabase) bağlanır, `fx*` giriş noktaları çözülür, efekt tipleri listelenir.
  (CShell'in kendisi ClientFx.dylib'i kendi dizininden `dladdr` ile bulur — `ClientFXDB.cpp` yaması.)
- `object`: Object.dylib motorun sınıf bağlama yolundan (`cb_LoadModule` → `ObjectDLLSetup`).
- `cshell`: bir alt süreç `CClientMgr::Init`'i **CShell'le birlikte** çalıştırır (`dsi_InitClientShellDE`
  → `bm_BindModule(CShell.dylib)` → `OnEngineInitialized`), ardından `client.cpp` ana döngüsünün
  yaptığını: `InitializeResources`, `PostInitializeResources`, N kare `CClientMgr::Update`
  (`--frames`). Çökme olursa sinyal + geri izleme `CSHELL-RUN` satırlarıyla yazılır; kabuğun konsol
  çıktısı (CPrint) `build/cshell-console.log`'a gider. `--shell-only` aynı şeyi süreç ayırmadan
  yapar (lldb için).
- Headless motorda olmayan render arayüzleri `engine/stubs_render_ifaces.cpp`'de (yalnız
  `ca_engine_headless`'e bağlanır): boş `ILTRenderMgr` ve CShell'in doğrudan çağırdığı üç
  `D3D9MDevice` üyesi (CShell bunları `-Wl,-U` ile yürütülebilir dosyadan alır; d3d motoru gerçeklerini
  dışa açar).

**Nerede duruyor.** Headless (null renderer): `OnEngineInitialized` tamamlanıyor (`SetRenderMode`
dahil, `CClientMgr::Init` = LT_OK); `InitializeResources` → `CInterfaceResMgr::InitStringList` →
`InitSysFonts`'ta `i_sys_font_mgr` NULL (ISysFontMgr null motorda yok; d3d motorunda CoreText ile
var). Native istemciyle (`build/bin/CombatArms`, d3d motoru) aynı yol daha ileri gidiyor:
string listesi ve fontlar yükleniyor, `CWeaponMgr` `Attributes\Weapons.txt`'i okurken `Weapon1`'in
mermisi `Colt_1911A1_MEU` mermi listesinde bulunamıyor, `aAmmoIds` boş kalıyor ve
`WEAPON::InitMembers` (`WeaponMgr.cpp:2214`) NULL okuyor — sıradaki iş bu veri ayrıştırma farkı.

Not: kabuk `_FINAL` olmayan yapılandırmada `Game\ETC\Test*.txt` hata ayıklama dosyaları yazar
(macOS'ta oyun kökünde ters bölülü adlarla görünür).

## Yamalar (hepsi küçük)

Aşama 1 yamaları (Aşama 3'ün 62 yaması için `patches/ENGINE`, `patches/LIBS/Common`'a ve
yukarıdaki bölüme bak; her yamalı satır `native port:` yorumu taşır):

| Yama | Neden |
|---|---|
| `lith/baselistcounter.h` | `CLTBaseList::CLTBaseList();` gövde içinde açık kurucu çağrısı (MSVC'ye özgü) silindi |
| `CryptMgr/blowfish.cpp`, `blowfish.h`, `cryptmgr_twofish_impl.h` | 32-bit kelimeler `unsigned long` idi (LP64'te 64-bit) → `uint32_t`. TwoFish ayrıca `-D_M_IX86=600` (yoksa big-endian varsayar) |
| `CryptMgr/cryptmgr.h` | `Encrypt(istream&, ostream&&)` aşırı yüklemesi: ButeMgr geçici `std::ofstream(...)`'i const olmayan referansa bağlıyor (MSVC uzantısı) |
| `rezmgr/rezmgr.cpp` | `#ifndef _WIN32` bloğundaki sahte `_splitpath/_findfirst/_strupr` (hep başarısız) compat ile çakışıyordu; `LTCOMPAT` tanımlıyken atlanır |

## Bilinen sorunlar / yapılacaklar

- ~~64-bit kesmeler uyarıydı~~ → Aşama 3'te `-Werror=` (yukarıya bak); ~~`_LTGUID` 24 bayt~~ → düzeltildi.
- `-fms-extensions` ile clang MSVC `_Interlocked*`/`_BitScan*` builtin'lerini sağlar (MSVC `long`
  → `int`); bunları `long*` ile çağıran kod LP64'te hatalıdır ve yamalanmalıdır.
- MSVC'ye özgü şablon gevşeklikleri her yerde yama ister: şablon parametresini gölgeleyen üyeler
  (`-fms-compatibility` olmadan hata), bağımlı tabandan `this->`'siz erişim, `typename`'siz bağımlı
  tipler, `friend t_Typedef;`.
- `ENGINE/sdk/inc/ltbasedefs.h:1670` `ObjArray` bağımlı taban sınıf üyesine `this->` olmadan erişiyor;
  örneklenirse yama gerekir. Gecikmeli şablon ayrıştırma sadece örneklenmeyenleri kurtarır.
- `LIBS/lith/dprintf.h`: `dprintf(unsigned, char*, …)` POSIX `dprintf(int fd, const char*, …)` ile
  aşırı yükleniyor; `dprintf(0, "…")` gibi çağrılar libc'ye gider (fd'ye yazar). Motor portunda yeniden adlandırılmalı.
- CString'i `printf/sprintf` varargs'ına doğrudan geçirmek clang'da derleme hatası
  (`-Wnon-pod-varargs`). `CString::Format` çözüldü; oyun kodundaki diğerleri `.GetString()` ister.
- `LIBS/stdlith/TimeSyncCalculator.cpp:19` orijinal hata: `m_DiffHistory[MaxDiffHistory] = 0` dizi dışı
  (sonraki üye zaten 0, zararsız).
- stdlith `DefStdlithAlloc/DefStdlithFree`'yi barındırıcıdan bekler (oyunda `GAME/Shared/GameAlloc.cpp`;
  testte `tests/test_butemgr.cpp`).
- `ltmem`: `ltmemstats/ltmemtrack` `bdefs.h` üzerinden motorun tamamını çekiyor; asgari
  `winsock2.h/conio.h/io.h` taklitleriyle derleniyor (USELTMEM/LTMEMTRACK tanımsız → malloc).
- `rezmgr` `Load()` şifreli bayt döndürür; ButeMgr `Parse(…, key, IV)` (TwoFish CBC, her dosyada
  taze IV) çözer. GAMEROOM.TXT'de veri kaynaklı "duplicate symbol GMS_SFM" uyarısı (Windows'ta da var).
- `rezutils.cpp` `%i` ile `long` basıyor (LE'de doğru çalışır). Transcode politikası: dar dize
  değişmezlerinin baytı değişeceği için CP949→UTF-8 sadece listedeki dosyalarda.
- `swscanf` (7 dosya), geniş iostream (5 dosya) henüz yok. (`MultiByteToWideChar` artık compat'ta.)
