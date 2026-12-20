# Combat Arms — Native macOS (arm64 + Metal) Portu

Hedef: Wine/Rosetta olmadan, istemciyi (Engine + CShell + Object + ClientFx) Apple Silicon'da
native çalıştırmak. Kaynak: `Source/src/CombatArms_UC/CombatArms`. Port kodu: `native/`.

## Ölçek (2026-10-05)

| Parça | Satır | Not |
|---|---|---|
| Motor çekirdeği (kernel/client/server/shared/model/world/physics/ui/sound) | ~205K | platform katmanı (`sys/win`, ~34K) sıfırdan yazılacak; Linux yolu yok |
| Renderer (render_a + render_b) | ~66K | tüm D3D9 çağrıları `CDirect3DDevice9Wrapper` + birkaç doğrudan kullanıcıdan geçiyor |
| Oyun (ClientShell ~530K, Object ~310K, ClientFx 14K, Shared 84K) | ~940K | Win32/ATL/IME/COM, 64-bit işaretçi kesmeleri |
| Kütüphaneler (ButeMgr, stdlith, lith, CryptMgr, CryptoPP, tinyxml, protobuf, snappy, UiLib) | ~300K | çoğu taşınabilir |

## Temel kararlar

1. **Derleyici/hedef:** Apple clang, arm64, C++17, `make`. Windows tipleri için `native/compat/` (DWORD, RECT, CRITICAL_SECTION, `_stricmp`, `*_s` CRT, `hash_map`→`unordered_map`, `CString`).
2. **`wchar_t` = 2 bayt:** her şey `-fshort-wchar` ile derlenir; `wcslen/wcscpy/swprintf/...` 16-bit sürümleri `native/compat/wcrt16` içinde sağlanır. Ağ paketleri (WCHAR alanlar) Windows sunucularıyla bayt-bayt uyumlu kalır.
3. **64-bit:** işaretçi↔`uint32` dönüşümleri (`OnCommand` parametreleri, `(uint32)this` bağlantı anahtarları, `MID_TRIGGER`) `uintptr_t`/handle tablosuna çevrilir; `IRowbind::Rowset` gibi tel yapıları sabit 32-bit düzenle yeniden yazılır.
4. **Renderer:** render_a mantığı korunur; altına **D3D9-alt-kümesi-on-Metal** (`native/d3d9metal`) konur: sabit fonksiyon pipeline'ı → anahtarlı MSL uber-shader + pipeline önbelleği, DTX → BC1/2/3/BGRA8, `*UP` çizimler → halka tampon, fan → liste. 7 FX + 3 PSH shader elle MSL'e çevrilir. HD/deferred yol (DREnable) atlanır.
5. **Platform:** pencere/giriş Cocoa (NSWindow + CAMetalLayer, NSEvent; DirectInput yerine), metin CoreText (GDI yerine), ses: motorun çağırdığı Miles API'si (`AIL_*`) kendi mikserimiz + CoreAudio üzerinde (`native/sound`, `make sound-test`), Bink → şimdilik stub.
6. **Atlanan/stub:** Nexon NMWrapper, Vivox, XignCode/WinLicense/EAC, Bandicam/YouTube, IE gömme, HWID (sabit değer), registry.

## Aşamalar (her biri çalışan bir çıktı verir)

| # | Aşama | Çıktı / kabul kriteri |
|---|---|---|
| 0 | Plan + iskelet | `native/` Makefile, compat başlıkları |
| 1 | Temel kütüphaneler native | stdlith, lith, rezmgr, ltmem, ButeMgr, CryptMgr arm64 derleniyor; REZ okuma + attribute çözme testleri geçiyor |
| 2 | **Metal görüntüleyici** | native `caviewer`: REZ'den DTX dokular, LTB modeller (iskelet animasyonu ile), dünya `.DAT` — renderer altyapısını ve animasyon düzenleme hedefini birlikte kurar |
| 3 | Motor çekirdeği headless | kernel/client/server/shared `sys/mac` (dosya, thread, zaman, dlopen, BSD UDP), null renderer ile açılıyor, REZ'leri yüklüyor |
| 4 | Oyun modülleri derleniyor | ClientFx → Object → ClientShell dylib'leri; `SetMasterDatabase` ile bağlanıyor — **tamam**: `make game` (985 dosya), `engine-test` üçünü yüklüyor, CShell `OnEngineInitialized`'ı geçiyor (bkz. native/README.md Aşama 4) |
| 5 | d3d9metal + drawprim + font | giriş ekranı ve menüler native çiziliyor |
| 6 | Giriş/lobby | native istemci `cae-lobby`'ye bağlanıp lobby'ye giriyor |
| 7 | Oyun içi | Fireteam / Cabin Fever native; dünya, modeller, efektler, ses |
| 8 | Paketleme | `CombatArms.app` (Wine'sız) + DMG |

**Durum (Aşama 5, renderer):** `make ENGINE_RENDERER=d3d engine-window` — motor kendi render_a/render_b
renderer'ı ile d3d9metal üzerinde (Cocoa NSWindow + CAMetalLayer ya da offscreen) açılır; ILTDrawPrim ile
DTX dokuları, ILTClient::RenderObjects ile LTB model, CoreText'e taşınan GDI ile CUIFont metni çizilir
(ayrıntılar: `native/README.md`, "Aşama 5"). Native istemci `make ENGINE_RENDERER=d3d client` →
`native/build/bin/CombatArms`: Engine.exe komut satırı, Cocoa ana döngüsü, Win32 pencere/mesaj katmanı
(CShell'in pencere alt sınıflaması dahil), DirectInput 8 Cocoa olayları üzerinde (motorun kendi InputMgr'ı),
CShell.dylib yoksa temiz kare çizen döngü ("Native istemci" bölümü).

Mevcut Wine tabanlı DMG, native port hazır olana kadar çalışan sürüm olarak kalır.
