# d3d9metal — Metal üzerinde Direct3D 9 (sabit fonksiyon alt kümesi)

Combat Arms native macOS arm64 portu için `render_a` / `render_b` / `ltrendermgr_impl`'in
kullandığı IDirect3DDevice9 alt kümesini Metal üzerinde uygular (NATIVE_PORT.md, Aşama 5).
Oyun renderer'ı neredeyse tamamen sabit fonksiyonlu olduğundan katmanın çekirdeği, D3D9
durumlarından anahtar üretip çalışma zamanında MSL derleyen bir **sabit fonksiyon emülatörüdür**.

```sh
cd native/d3d9metal
make             # build/libd3d9metal.a
make test        # offscreen testler -> tests/out/*.png (229 kontrol)
make wrapcheck   # render_a'nın değiştirilmemiş d3d_device_wrapper.h'ı + render_a tarzı D3DX kullanımı derleniyor mu
./build/d3d9m_tests --only ops|ui|lightmap|lighting|blend|rtt|d3dx|d3d9|precompile|rhwz|stress|fx|psh|d3dxtex|review [--frames N]
MTL_DEBUG_LAYER=1 make test          # Metal API doğrulaması ile (temiz geçiyor)
D3D9M_SHADER_SALT=x ./build/d3d9m_tests --only ops   # OS shader önbelleğini atlat (soğuk derleme ölçümü)
D3D9M_DUMP_RT=/tmp/rt <program>   # ekran dışı render target 0, bırakıldığında /tmp/rt_NN.png (ilk 64)
D3D9M_GAME_DIR=<dizin> make test   # açılmış oyun verisi (SHADERS/, UI_SCR_COMMON/ ...)
```

Testler oyun verisini (gerçek `.FX`/`.PSH` metinleri, DTX'ler) `D3D9M_GAME_DIR`'den, yoksa çalışma
dizininden ya da test ikilisinden yukarı doğru bulunan ilk `Services/DServer/Game`'den okur (ana
checkout'ta durur; altındaki git worktree'leri aynısını bulur).

Toolchain: Apple clang, C++17 + Objective-C++ (ARC), Metal (MSL `newLibraryWithSource` ile
çalışma zamanında derlenir; `metal` komutu gerekmez). Bağımlılık yok; `native/compat`'a
dokunmaz (yalnızca varsa `win32types.h` tiplerini kullanır).

## Dosyalar

| Dosya | İçerik |
|---|---|
| `include/d3d9m_types.h` | d3d9types/d3d9caps/d3d9.h ile **aynı sayısal değerlere** sahip temiz yeniden yazım: D3DFORMAT, D3DRS_*, D3DTSS_*, D3DSAMP_*, D3DTOP_*, D3DTA_*, D3DFVF_*, D3DPT_*, D3DMATRIX, D3DVIEWPORT9, D3DLIGHT9, D3DMATERIAL9, D3DVERTEXELEMENT9, D3DCAPS9, D3DPRESENT_PARAMETERS, HRESULT kodları … `LTCOMPAT_WIN32TYPES_H` tanımlıysa compat tipleri kullanılır, yoksa kendi yedek tanımları. Win32 `BOOL` başlıklarda `D3D9M_BOOL` (= int) olarak geçer: Objective-C'de `BOOL` = `bool` olduğu için aynı bildirimler iki dilde de aynı C++ ABI'sini verir. |
| `include/d3d9m.h` | COM tarzı sınıflar (AddRef/Release): `D3D9MDevice`, `D3D9MTexture`, `D3D9MCubeTexture`, `D3D9MSurface`, `D3D9MVertexBuffer`, `D3D9MIndexBuffer`, `D3D9MVertexDeclaration`, `D3D9MVertexShader/PixelShader`, `D3D9MQuery`, `D3D9MStateBlock`, `D3D9MDirect3D`; uzantılar: `D3D9MCreateDevice`, `D3D9MCustomPipeline`, istatistik, shader ön-derleme. Saf C++ (Obj-C tipi yok). Metot imzaları IDirect3D*9 ile birebir. |
| `include/d3d9m_names.h` | `IDirect3DDevice9 = D3D9MDevice`, `IDirect3DTexture9 = D3D9MTexture`, `LPDIRECT3D…` vb. takma adlar — motor `<d3d9.h>` yerine bunu içerir. |
| `include/d3d9m_d3dx.h` | Renderer'ın kullandığı D3DX matematik alt kümesi (D3DXMATRIX/VECTOR, Identity/Multiply/Transpose/Inverse/Translation/PerspectiveFovLH/PerspectiveLH/OrthoLH/OrthoOffCenterLH/LookAtLH, Vec3Transform/TransformCoord/Project, GetDeclVertexSize), header-only; sonunda `d3d9m_d3dx9.h`'ı içerir. |
| `include/d3d9m_d3dx9.h` | D3DX'in geri kalanı (bildirimler): `ID3DXBuffer`, `ID3DXInclude` (+`STDMETHOD`), `ID3DXEffect`/`ID3DXBaseEffect`/`ID3DXEffectPool`, `D3DXHANDLE`, `D3DX*_DESC`, `D3DXCreateEffect(Ex/FromFile)`, `D3DXCreateEffectPool`, `D3DXAssembleShader(FromFile)`, doku G/Ç'si (`D3DXCreateTextureFromFile*`, `D3DXGetImageInfoFromFile*`, `D3DXLoadSurfaceFrom{Memory,Surface,FileInMemory}`, `D3DXFilterTexture`, `D3DXSave{Surface,Texture}ToFile*`), `D3DX_FILTER_*`, `D3DXIFF_*`, `D3DXSHADER_*`, `D3DXFX_*`, `D3DXERR_*`. |
| `src/d3dx_fxlib.{h,cpp}` | **Efekt/shader kayıt defteri**: 7 `.fx` + 3 `.psh`'nin elle yazılmış MSL portları ve D3DX derleyicisinin üreteceği tablo (parametreler + varsayılanlar + sabit register'ları, sampler_state blokları, teknikler, pass'lerin render state'leri ve sampler register bağlamaları). Kaynak metin boşluk-duyarsız FNV-1a hash ile tanınır. |
| `src/d3dx_effect.mm` | `ID3DXEffect` uygulaması (kayıttan), `D3DXCreateEffect*`, havuz, `ID3DXBuffer`, `D3DXAssembleShader` ve `Create{Pixel,Vertex}Shader` kancası (MSL portunu otomatik `SetReplacement`). |
| `src/d3dx_tex.mm` | D3DX doku G/Ç'si: ImageIO (PNG/JPG/BMP/TGA/GIF/TIFF okuma, PNG/JPG yazma), kendi DDS okuyucusu, BMP/TGA/DDS/HDR yazıcıları, ~30 D3DFORMAT için piksel kod çözücü/kodlayıcı, DXT1–5 çözücü + BC1/BC3 kodlayıcı (ana eksen uydurma), NONE/POINT/LINEAR/BOX ölçekleme, renk anahtarı. |
| `src/ffgen.{h,cpp}` | Durum anahtarları (`VSKey`, `FSKey`), uniform blokları ve MSL üretici (vertex: pozisyon/XYZRHW, vertex blending, ışıklandırma, sis, texgen, doku matrisi; fragment: 8 aşamalı texture stage zinciri, alpha test, sis). Saf C++. |
| `src/device.mm` | Cihaz: oluşturma, komut tamponu/kare yönetimi, render pass'ler, tüm Set/Get durumları, kaynak oluşturma, caps, state block'lar, custom pipeline API'si. |
| `src/draw.mm` | Çizim yolu: anahtar inşası, pipeline/depth-stencil/sampler önbellekleri, uniform yükleme, Draw*, Clear, StretchRect, ColorFill, GetRenderTargetData, Update*, Present (gamma). |
| `src/resources.mm` | Doku/surface depolama (gölge kopya, Lock/Unlock, yükleme/geri okuma), VB/IB yeniden adlandırma, shader nesneleri, query'ler. |
| `src/formats.mm` | D3DFORMAT → MTLPixelFormat tablosu + piksel dönüşümleri, FVF/decl → vertex düzeni, kare başına halka ayırıcı. |
| `src/direct3d.mm` | IDirect3D9 alt kümesi (adaptör, mod listesi, Check*, CreateDevice). |
| `tests/` | Offscreen sahneler (yalnızca D3D9 API'si ile), PNG yazımı, DTX yükleyici + CPU BC çözücü (referans), `wrapper_compile_check.cpp`; `test_fx.mm` (efektler, ps.1.x, D3DX doku G/Ç'si — CPU referans örnekleyicisiyle), `d3dx_compile_check.cpp` (render_a tarzı D3DX kullanımı derleme kontrolü); `test_review.mm` (renderer inceleme düzeltmeleri R1, R14, R2, R16, R18). |

## Mimari

**Cihaz ve gönderim.** Kayıt sırasında bir `MTLCommandBuffer`, render
target'a göre tembel açılan bir `MTLRenderCommandEncoder`. RT/DS değişince, blit gerektiğinde
(doku güncellemesi, StretchRect, mip üretimi) ya da Present'te pass kapanır; sonraki çizim
`Load` ile yeni pass açar. 3 kare uçuşta (semafor); her komut tamponu bir seri numarası alır,
tamamlanma handler'ı `completedSerial`'ı ilerletir. Kaynaklar `lastUse` serisini tutar → "GPU
hâlâ kullanıyor mu?" sorusu tek karşılaştırma. Komut tamponu, encoder, pass tanımlayıcısı ve
drawable'lar onları oluşturan yerde yerel `@autoreleasepool` içinde alınır (R4: motor döngüsü bir
havuz içinde dönmese de kare başına AGX encoder sızmaz).

**`D3DCREATE_MULTITHREADED` (R16).** Bayrakla oluşturulan cihazda her `IDirect3DDevice9` ve kaynak
giriş noktası (doku/surface/VB/IB/declaration/shader/query/state block metotları ve yıkıcıları)
cihaz genelindeki tek bir özyinelemeli kilidi çağrı boyunca tutar (D3D9 çalışma zamanının cihaz
kritik bölümü); render_a cihazı hep bu bayrakla açar. Bayrak yoksa kilit yok. `AddRef`/`Release`
her zaman atomik (D3D9'da da interlocked). Kilit sahip iş parçacığı ve derinlik tutan bir
`os_unfair_lock` (`D3D9MRecursiveLock`): oyun karede on binlerce cihaz çağrısı yapıyor ve
`std::recursive_mutex` (pthread'in özyinelemeli yolu) bir Cabin Fever turunun ana iş parçacığı
örneklerinin %11'indeydi.

**Durum takibi.** Tüm RS/TSS/sampler/transform/ışık/malzeme değerleri D3D varsayılanlarıyla
tutulur; her Set* çağrısı yalnızca kirli bitleri işaretler (PSO, DSS, raster, viewport, scissor,
VS/PS uniform, doku, stencil ref, blend color, palet). Çizimde yalnızca kirli olanlar encoder'a
gönderilir; encoder bağlamaları pipeline değişiminde korunur.

**Sabit fonksiyon emülasyonu.** Çizim anında durumdan iki POD anahtar üretilir:
* `VSKey`: vertex nitelik türleri (FVF ya da declaration'dan), XYZRHW, vertex blending (0/1–3
  ağırlık, indeksli palet), ışıklandırma + 8 ışığın tipleri, malzeme kaynakları (COLORVERTEX),
  specular/localviewer/normalize, sis modu, aşama başına TEXCOORDINDEX/TCI üretimi/TTFF sayısı,
  point size, varying maskesi.
* `FSKey`: 8 aşama için COLOROP/ALPHAOP + 3'er argüman (COMPLEMENT/ALPHAREPLICATE dahil),
  RESULTARG (CURRENT/TEMP), bağlı doku tipi (yok/2D/küp), projeksiyon; alpha test fonksiyonu,
  sis (vertex faktörü / tablo EXP-EXP2-LINEAR), specular ekleme, point sprite.

Kullanılmayan argümanlar sıfırlanır (permütasyon azaltma). Anahtar başına bir MSL fonksiyonu
üretilip derlenir (`vsCache`/`fsCache`); `MTLRenderPipelineState` (fonksiyonlar + vertex
descriptor/stride + RT/DS formatları + blend/writemask) ve `MTLDepthStencilState`,
`MTLSamplerState` ayrıca önbelleklenir. Hızlı yol: (VSKey, FSKey, PSO girdileri) üçlüsünün tek
hash'i → pipeline (yoğun durum değişiminde ~0.5 µs/çizim).

**Koordinat/rasterizasyon kuralları.**
* Matrisler D3D bellek düzeninde doğrudan MSL `float4x4`'e gider (D3D satır vektörü `v*M` ≡
  MSL `M*v`; transpoze yok — viewer README'deki not). World·View ve normal matrisi (ters-devrik)
  CPU'da hesaplanıp palet tamponuna yazılır; ışıklar çizim anındaki view ile göz uzayına çevrilir.
* Cull: `D3DCULL_CCW` (varsayılan) → `setFrontFacingWinding:Clockwise` + `MTLCullModeBack`,
  `D3DCULL_CW` → `MTLCullModeFront`; iki yüzlü stencil'de D3D "CW" seti = Metal ön yüz.
* **D3D9 piksel merkezleri:** D3D9'da piksel merkezi tamsayı koordinatta, Metal'de +0.5'te.
  XYZRHW için `x+0.5, y+0.5`'ten NDC kurulur (z: viewport MinZ/MaxZ'ye göre geri eşlenir, w=1/rhw
  → perspektif-doğru interpolasyon); dönüştürülen geometri için klip uzayında yarım piksel kaydırma.
  UI'daki klasik "-0.5" ofsetleri böylece texel'i piksele tam oturtur (test: 256×256 DXT5 logo
  LINEAR filtreyle 65536 pikselin hepsi CPU referansıyla eşleşiyor; 1 piksellik satır/sütunlar tam).
* **XYZRHW z ve viewport derinlik aralığı:** D3D9 önceden dönüştürülmüş köşeleri viewport'un
  MinZ/MaxZ aralığına göre kırpmaz. Bu yüzden z ∈ [0,1] olan bir XYZRHW köşesinin NDC z'si [0,1]'e
  sıkıştırılır (`saturate`): MinZ=0.1 iken z=0 çizilir ve derinliği MinZ olur. [0,1] dışındaki z
  (ör. 1.5) kırpılmaya devam eder. Motor "really close" geçişinden sonra MinZ=0.1 bırakıyor;
  karakter oluşturma ekranının z=0 metni ve imleci bu yüzden Metal'de kırpılıyordu (test:
  `d3d9m_tests --only rhwz`).
* Depth bias: sabit kısım vertex shader'da NDC ofseti olarak (`DEPTHBIAS/(MaxZ-MinZ)`, D3D'nin
  [0,1] derinlik birimiyle aynı), eğim kısmı `setDepthBias:slopeScale:`.
* Tüm D3D derinlik formatları `Depth32Float_Stencil8` (Apple GPU'da 24-bit yok). RT'den büyük DS
  (D3D9'da serbest, motor kullanıyor) Metal'de de geçerli: gerçek tampon paylaşılır. Yetenek
  sorguları D3D9 donanımı gibi D32, D24X4S4 ve D15S1'i derinlik için sunmaz (R1: render_a'nın
  varsayılan ZBitDepth 32 isteği D24S8'e düşer, stencil tamponu olur ve Z ile birlikte temizlenir).
  Yeni bir DS dokusu ilk pass'inde derinlik 1.0 / stencil 0'a temizlenir (Metal belleği tanımsız).
* Konum değişmezliği (R14): tüm vertex çıktılarında `[[position, invariant]]` ve her MSL
  kütüphanesinde `preserveInvariance`; `ZFUNC EQUAL` geçişleri (lightmap, dinamik ışık, gölge)
  taban geçişinin piksellerini birebir kaplar.
* `D3DSAMP_MIPMAPLODBIAS` (R2): örnekleyici başına bias PS uniform'u; sabit fonksiyon, ps.1.x ve
  efekt portlarındaki her örnekleme `sample(s, uv, bias(...))` (2D ve küp). render_a her bağlamada
  -1 verir (`MipMapBias`).

**Kaynaklar.**
* Dokular: Lock/Unlock bir CPU gölge kopyası (D3D bellek düzeninde) üzerinden; Unlock kirli
  dikdörtgeni yükler. GPU dokuyu kullanmıyorsa `replaceRegion`, kullanıyorsa halka tampondan
  komut akışı içinde blit (D3D sıralaması korunur). RT'ye çizilen dokular kilitlenince GPU'dan
  geri okunur. SYSTEMMEM/SCRATCH yalnızca CPU. DXT1/3/5 → BC1/2/3 (DXT2/4 yaklaşık), A8R8G8B8 →
  BGRA8, X8 formatları alfa=1 swizzle görünümü, A8/L8/A8L8/L16 swizzle'lı tek/iki kanal,
  V8U8/Q8W8V8U8/V16U16 snorm, 16-bit renk formatları (565/1555/4444/332…) yüklemede BGRA8'e
  çevrilir, float formatlar doğrudan. AUTOGENMIPMAP → blit `generateMipmaps` (ilk örneklemeden önce).
* VB/IB: paylaşımlı `MTLBuffer`. `DISCARD` + GPU kullanıyorsa tampon **yeniden adlandırılır**
  (tampon başına geri dönüşümlü havuz), `NOOVERWRITE` aynı belleği verir, bayraksız kilit GPU
  kullanırken kopyalayıp yeniden adlandırır. `*UP` çizimler, uniform'lar, fan indeksleri kare
  başına halka ayırıcıdan (3 dilim, 4 MB'lık parçalar, kare sonunda sıfırlanır).
* TRIANGLEFAN → 32-bit indeksli üçgen listesi (indeksli fan'da kaynak indeksler CPU'dan okunur).
  Hizasız indeks ofsetleri halkaya kopyalanır; `BaseVertexIndex` → Metal `baseVertex`.

**Clear / StretchRect / ColorFill / Present.** Tam hedef Clear'ı bir sonraki pass'in
`loadAction=Clear`'ına çevrilir (pass kapanırsa yine uygulanır); kısmi Clear (rect/viewport/
scissor) dahili tam ekran dörtgen + scissor ile. StretchRect aynı boyut/format ise blit kopya,
değilse ölçekleyen çizim (POINT/LINEAR). Present: arka tampon → (CAMetalLayer drawable'ı ya da
offscreen "ön tampon") tam ekran pass; boyut farklıysa ölçekler. **Gamma rampası** (R3) D3D9'daki
gibi yalnız tam ekran (`Windowed == FALSE`) swap chain'de uygulanır; pencere modunda
`SetGammaRamp` saklanır (`GetGammaRamp` geri verir) ama görüntü değişmez. `Reset`
`pp.Windowed`'ı kopyalar. `GetFrontBufferData` görüntülenen görüntüyü verir.

**IDirect3D9 cihaz tipleri (R18).** `GetDeviceCaps` ve `Check*` sorguları `D3DDEVTYPE_REF` için
HAL ile aynı cevabı verir (D3D9 çalışma zamanı ve wined3d da öyle); render_a'nın
`BuildDeviceList`'i her formatı HAL ve REF için sorduğundan konsola "CheckDeviceType false"
düşmez. `CreateDevice(REF)` oyuncu makinesindeki gibi `D3DERR_NOTAVAILABLE` (d3dref9.dll yok);
`PickDefaultDev` REF'i yalnız `RefRast` konsol değişkeniyle seçer. `D3DDEVTYPE_SW` sunulmaz.

**Özel MSL pipeline'ları (porlanan .fx / .psh'nin altyapısı).**
```cpp
D3D9MCustomPipelineDesc d; d.mslSource = src; d.fragmentEntry = "fs_bloom"; // vertexEntry ops.
dev->CreateCustomPipeline(&d, &pipe);
dev->SetCustomPipeline(pipe);   // ya da: pixelShader->SetReplacement(pipe) (.psh nesnesine bağla)
dev->SetPixelShaderConstantF(0, params, n);   // fragment [[buffer(1)]] c[224]
```
Kaynak, `D3D9MDevice::GetMSLPrelude()` başlangıcıyla derlenir: `D3D9MVaryings` (pos, diffuse,
specular, fog, tc0..tc7), `D3D9MVSUniforms`, `D3D9MPSUniforms`. Bağlamalar: fragment
`[[buffer(0)]]` PS uniform'ları, `[[buffer(1)]]` PS sabitleri, `[[texture(i)]]/[[sampler(i)]]` =
SetTexture/SetSamplerState(i); vertex `[[buffer(0)]]` VS uniform'ları, `[[buffer(1)]]` world-view
paleti, `[[buffer(2)]]` VS sabitleri, nitelikler `D3D9M_ATTR_*`. Vertex fonksiyonu verilmezse
sabit fonksiyon vertex aşaması (tüm varying'leri yazan sürümü) kullanılır — XYZRHW tam ekran
dörtgenlerle çizilen post efektleri (bloom, gblur, saturate, nightvision, blackandwhite, jitter,
refract) için yeterli. Blend/depth/stencil/cull/scissor her zamanki render state'lerden gelir.
`CreatePixelShader` ile oluşturulan nesne bytecode hash'ini (`BytecodeHash()`) tutar; porlanan
.psh MSL'i bu nesneye `SetReplacement` ile bağlanınca motor kodu değişmeden çalışır.
Çizim başına çözümleme (D3D9 kuralları): fragment = `SetCustomPipeline`'ın fragment fonksiyonu, yoksa
bağlı pixel shader'ın replacement'ı; vertex = `SetCustomPipeline`'ın vertex fonksiyonu, yoksa bağlı
vertex shader'ın replacement'ı; yoksa sabit fonksiyon. **XYZRHW (POSITIONT) köşeler her vertex
shader'ı atlar** (D3D9/wined3d davranışı). Yalnızca-vertex pipeline'lar (FF fragment) desteklenir.
Özel fragment fonksiyonunun bağlı olmayan sampler'ları (0,0,0,1) okur (D3D9'da NULL doku). Aynı MSL
kaynağı cihaz başına bir kez derlenir (`customLibCache`); PSO önbellek anahtarı pipeline'ı adresiyle
değil benzersiz `m_id` ile tanır (serbest bırakılıp aynı adrese düşen yeni pipeline eski PSO'yu almasın).

## D3DX efektleri ve shader'lar (Aşama 5b)

**Neden derleyici değil kayıt defteri:** oyunun HLSL'i sabit ve az (7 efekt, 3 ps.1.x), istemcide
derlenmiş `.fxo` yok, motor efektleri **kaynak metinden** `D3DXCreateEffect` ile kurar
(`LTEffectImpl::Recreate`; dosya adı D3DX'e gitmez). Bu yüzden `D3DXCreateEffect` metnin boşluk/CRLF
duyarsız hash'ini kayıtta arar; bulamazsa `D3DXERR_INVALIDDATA` + hata tamponunda açık mesaj
("no MSL port registered … hash 0x…") döner. Kayıtlı efektler (SHADERS.rez, `Services/DServer/Game`'deki
kopyalarla aynı): `FULLSCREEN/{BLOOM,GBLUR,JITTER,NIGHTVISION,SATURATE,BLACKANDWHITE}.FX`,
`SPRITE/REFRACT.FX`. (FX.rez'deki eski GBLUR/JITTER varyantları `FX\` önekli yolda olduğu için
oyun tarafından yüklenmez; kasıtlı olarak kayıtlı değil — testte reddedildiği doğrulanır.)

**ID3DXEffect semantiği** (`d3dx_effect.mm`):
* Parametreler isimle ya da tutamaçla (`D3DXHANDLE` = iç nesne adresi; değilse isim olarak çözülür).
  `SetFloat/FloatArray/Vector/VectorArray/Int/Bool(Array)/Matrix(Array/PointerArray)/MatrixTranspose*/
  Value/Texture` + Get'leri. `const` global'ler (ör. SATURATE `Desat`, BLOOM `weights7`) D3DX'teki
  gibi ayarlanabilir parametredir; varsayılanlar HLSL başlatıcılarından. `SetTexture` referans tutar.
* Matris kuralı: `SetMatrix(M)` HLSL değerini M yapar, `SetMatrixTranspose(M)` Mᵀ; MSL'de
  `mul(M, v)` = satır register'larıyla `dot` (REFRACT'ta oyun D3D-konvansiyonlu matrisleri
  `SetMatrixTranspose` ile verir → `mul(worldMatrix, p)` = `p·World`).
* `Begin(&n, 0)`: tekniğin dokunduğu her durumu kaydeder (render state'ler, kullanılan sampler
  register'larının sampler state'leri + dokuları, özel pipeline, sabit register'ları);
  `End()` geri yükler (`D3DXFX_DONOTSAVE*` bayrakları desteklenir). `BeginPass` pass'in render
  state'lerini, sampler_state'lerini, dokularını, shader'larını ve sabit bloğunu uygular; sonradan
  değişen parametreler yalnızca `CommitChanges` ile cihaza gider (D3DX gibi). Shader atamayan pass
  (REFRACT `MultiplyBlend`) mevcut shader'lara dokunmaz. sampler_state'te olmayan durumlar cihazdakiler
  olarak kalır (JITTER/NIGHTVISION `g_RTT` filtresi gibi).
* Sampler register'ları: HLSL derleyicisinin ataması (pixel shader'ın kullandığı sampler'lar bildirim
  sırasıyla s0, s1…). Sabitler her iki aşamaya da aynı blok olarak yüklenir (`d3dx_fxlib.h`).
* `FindNextValidTechnique`, `GetTechniqueDesc/ByName`, `ValidateTechnique`, `GetPassDesc`,
  `IsParameterUsed`, `CloneEffect`, efekt havuzu (`shared` parametre yok; havuz kabul edilip tutulur).

**MSL portlarında dikkat edilen D3D9 ayrıntıları:**
* Efekt vertex shader'ları klip uzayı konumuna D3D9 yarım-piksel ofsetini ekler (`fx_pos`), böylece
  `sign(pos)` tam ekran dörtgenleri ve `uv = px/W` örneklemesi D3D9'daki texel sınırlarına aynen düşer
  (bilinear'de %50/%50 karışım — D3D9'un meşhur yarım-texel bulanıklığı korunur).
* `half` = float; HLSL `float4 → float` ataması `.x` (JITTER/NIGHTVISION `interference`);
  `lerp` = `mix`; `smoothstep` aynı tanım; `(VS_OUTPUT)0` → tüm varyingler 0.
* ps_2_0 `sqrt(x)` donanımda `rcp(rsq(|x|))` → `sqrt(abs(x))` (REFRACT normal z'si).
* vs_1_1 `oD0` [0,1]'e kırpılır.
* ps.1.x: sabitler [-1,1]'e, ara sonuçlar ±`PixelShader1xMaxValue` (8)'e kırpılır; `def c0` uygulama
  sabitini ezer (BLURSHADOW); `_bx2` = (x−0.5)·2; `texm3x3pad`×2 + `texm3x3vspec`: N = M·n,
  E = (t1.w, t2.w, t3.w), R = 2(N·E)/(N·N)·N − E, küp doku örneği; `mul_x2 r0.rgb` + eşli `mul r0.a`.
* `D3DXAssembleShader` kayıtlı .psh metni için D3D9 token akışı döndürür: sürüm token'ı + `'D3MR'`
  yorum bloğu (port adı) + END. `CreatePixelShader/CreateVertexShader` bu bloğu görünce MSL portunu
  otomatik bağlar → `ltpixelshadermgr` değişmeden çalışır. Bilinmeyen metin: `D3DXERR_INVALIDDATA` + mesaj.
* render_a'nın oluşturduğu 3 vertex shader (`GAME_HD/PS/defaultvs.fxc`, `skelmeshvs.fxc`,
  `reproject_frame_vs.fxc`) yalnızca HD/deferred ya da CSM gölge yolunda yüklenir
  (`m_bEnableDeferredRenderer || m_bRenderingShadowMaps`) ve istemcide `GAME_HD` yok → atlandı;
  vertex shader replacement yolu (yalnızca-vertex pipeline) gerekirse hazır.

**D3DX doku G/Ç'si** (`d3dx_tex.mm`):
* `D3DXLoadSurfaceFromMemory`: render_a'nın asıl DTX yükleme yolu (`CTextureManager::UploadRTexture`)
  aynı format + aynı boyutta **satır kopyası** hızlı yoluna düşer; aksi halde kaynak dikdörtgen float
  RGBA'ya çözülür → renk anahtarı (eşleşen piksel saydam siyah) → NONE (kırpma, dışı saydam siyah) /
  POINT / LINEAR / BOX-TRIANGLE ölçekleme → hedef formata kodlanır (DXT hedefleri dahil).
* `D3DXCreateTextureFromFileInMemoryEx`: `D3DX_DEFAULT` boyutu 2'nin kuvvetine yuvarlar (FILTER_NONE
  ile görüntü sol üstte, kalan saydam siyah), `D3DX_DEFAULT_NONPOW2`/`D3DX_FROM_FILE` aynen;
  `D3DFMT_UNKNOWN` → dosya formatı (R8G8B8 → X8R8G8B8); DDS mip zinciri boyutlar uyuyorsa aynen,
  eksik seviyeler `D3DXFilterTexture` (BOX) ile.
* `D3DXSaveSurfaceToFile*`: render target'lar (arka tampon) `GetRenderTargetData` ile okunur; JPG/PNG
  ImageIO (JPG kalite 0.95, alfa yalnızca PNG'de), BMP/TGA/DDS/HDR doğrudan yazılır. Renk yönetimi
  yapılmaz (D3DX gibi ham değerler; okuma tarafında ham piksel yolu, gerekirse ön çarpımsız çevrim).

**Shader ısıtma.** Soğuk (hiç derlenmemiş) bir MSL fonksiyonu ~55 ms; OS shader önbelleği
sonraki çalıştırmalarda bunu ~0.03 ms'ye indirir. `SaveShaderKeys(path)` görülen tüm anahtarları
yazar; `PrecompileShaderKeys(path)` bunları paralel derler (soğukta ~9 ms/fonksiyon duvar
saati, M2 Pro) — yükleme ekranında çağrılıp oyun içi takılmalar önlenir.

## Desteklenen durumlar (render_a'nın kullandıkları)

* **Render state:** ZENABLE/ZWRITEENABLE/ZFUNC, ALPHABLENDENABLE/SRCBLEND/DESTBLEND/BLENDOP
  (+ SEPARATEALPHABLEND, BLENDFACTOR, BOTHSRCALPHA), ALPHATESTENABLE/ALPHAREF/ALPHAFUNC,
  CULLMODE, FILLMODE (SOLID/WIREFRAME), COLORWRITEENABLE(1..3), STENCIL* + TWOSIDED/CCW_*,
  SCISSORTESTENABLE, DEPTHBIAS/SLOPESCALEDEPTHBIAS, FOGENABLE/FOGCOLOR/FOGSTART/FOGEND/
  FOGDENSITY/FOGVERTEXMODE/FOGTABLEMODE/RANGEFOGENABLE, LIGHTING/AMBIENT/SPECULARENABLE/
  NORMALIZENORMALS/LOCALVIEWER/COLORVERTEX/*MATERIALSOURCE, TEXTUREFACTOR, VERTEXBLEND/
  INDEXEDVERTEXBLENDENABLE, POINTSIZE*/POINTSCALE*/POINTSPRITEENABLE.
* **Texture stage:** COLOROP/ALPHAOP: DISABLE, SELECTARG1/2, MODULATE/2X/4X, ADD, ADDSIGNED(2X),
  SUBTRACT, ADDSMOOTH, BLENDDIFFUSE/TEXTURE/FACTOR/CURRENTALPHA, BLENDTEXTUREALPHAPM,
  MODULATEALPHA_ADDCOLOR, MODULATECOLOR_ADDALPHA, MODULATEINVALPHA_ADDCOLOR,
  MODULATEINVCOLOR_ADDALPHA, DOTPRODUCT3, MULTIPLYADD, LERP, BUMPENVMAP(LUMINANCE);
  argümanlar DIFFUSE/CURRENT/TEXTURE/TFACTOR/SPECULAR/TEMP/CONSTANT + COMPLEMENT/ALPHAREPLICATE;
  COLORARG0/ALPHAARG0/RESULTARG; TEXCOORDINDEX (+ TCI_CAMERASPACENORMAL/POSITION/
  REFLECTIONVECTOR), TEXTURETRANSFORMFLAGS (COUNT1–4, PROJECTED), BUMPENVMAT*/LSCALE/LOFFSET.
* **Sampler:** ADDRESSU/V/W (WRAP/MIRROR/CLAMP/BORDER/MIRRORONCE), MAG/MIN/MIPFILTER
  (NONE/POINT/LINEAR/ANISOTROPIC), MAXANISOTROPY, MAXMIPLEVEL, BORDERCOLOR (yaklaşık).
* **Transform:** WORLD, WORLDMATRIX(0..255), VIEW, PROJECTION, TEXTURE0..7; MultiplyTransform.
* **Vertex:** FVF XYZ/XYZW/XYZRHW/XYZB1–5 (+LASTBETA_UBYTE4/D3DCOLOR), NORMAL, PSIZE, DIFFUSE,
  SPECULAR, TEX0–8 + TEXCOORDSIZE1–4; vertex declaration (tüm DECLTYPE'lar; 4 stream).
* **Çizim:** DrawPrimitive, DrawIndexedPrimitive (16/32-bit, BaseVertexIndex),
  DrawPrimitiveUP, DrawIndexedPrimitiveUP; POINTLIST/LINELIST/LINESTRIP/TRIANGLELIST/STRIP/FAN.
* **Diğer:** Clear (rect'li), SetRenderTarget (MRT 4)/SetDepthStencilSurface (viewport/scissor
  sıfırlama dahil), StretchRect, ColorFill, GetRenderTargetData, GetFrontBufferData,
  UpdateSurface, UpdateTexture, CreateTexture/CubeTexture/RenderTarget/DepthStencilSurface/
  OffscreenPlainSurface/VertexBuffer/IndexBuffer/VertexDeclaration, SetGammaRamp, Reset,
  EVENT query (GPU tamamlanma), SetLight/LightEnable/SetMaterial (8 aktif ışık), state block'lar.

## Yaklaşıklamalar

* Tablo sisi (FOGTABLEMODE) göz uzayı z'si ile (W-fog) hesaplanır; Z-fog (cihaz derinliği) yok.
* XYZRHW köşelerde doku matrisi uygulanmaz (D3D9/wined3d davranışı), PROJECTED bölmesi uygulanır.
* TCI_SPHEREMAP yaklaşık; PREMODULATE = SELECTARG1; BUMPENVMAP önceki aşamanın dokusunun
  r/g'sini du/dv, LUMINANCE varyantı b'yi parlaklık olarak kullanır.
* Her aşama sonucu [0,1]'e kırpılır (SUBTRACT/ADDSIGNED dahil). Bağlı olmayan doku = (1,1,1,1).
* BORDERCOLOR yalnızca saydam siyah / opak siyah / opak beyaz. Occlusion query hep 1 döner.
* State block'lar tüm durumun anlık görüntüsü (Begin/EndStateBlock, End anındaki durumu kaydeder).
* 16-bit renk formatları ve R8G8B8 GPU'da BGRA8 (2× bellek). DS kilitleme/geri okuma yok.
* GPU BC1/2/3 çözümü CPU referansından en fazla 3 seviye farklı (yuvarlama).

## Desteklenmeyenler (render_a taramasına göre; parantez içi: çağrı/kullanım sayısı)

* Gerçek shader bytecode/HLSL yürütme yok: yalnızca kayıtlı 7 efekt + 3 ps.1.x çalışır (HD yolunun
  `.fxc`'leri yok). `ProcessVertices` (1), patch'ler (3),
  `CreateVolumeTexture` (1), ek swap chain (1), `SetClipPlane` (1, saklanır, uygulanmaz),
  palet dokular (P8/A8P8, `SetPaletteEntries`), cursor (`SetCursorProperties`, no-op).
* MSAA (`D3DMULTISAMPLE_*`): yalnızca NONE raporlanır; `MULTISAMPLEANTIALIAS/MASK` (1+1) yok sayılır.
* Yok sayılan RS: CLIPPING (6), DITHERENABLE (3), SHADEMODE FLAT (2 kullanım, hepsi GOURAUD),
  EDGEANTIALIAS/ANTIALIASEDLINEENABLE (1), SRGBWRITEENABLE (1), WRAP0–15, TWEENFACTOR /
  D3DVBF_TWEENING, FILLMODE POINT (→ tel kafes). Sampler: SRGBTEXTURE.
* Formatlar: P8, A8P8, YUY2, UYVY, R8G8_B8G8, G8R8_G8B8, CxV8U8, A2W10V10U10, Q16W16V16U16,
  A1, W11V11U10 (DX8; `CheckDeviceFormat` "yok" der).
* Metal strip çizimlerinde 0xFFFF/0xFFFFFFFF indeksini her zaman primitive restart sayar; D3D9
  saymaz (indeksli TRIANGLESTRIP'te bu indeks kullanılırsa farklılık; render_a'da 8 strip kullanımı).
* D3DX: palet formatları (P8), küp/hacim doku *dosyası* oluşturma (`D3DXCreateCubeTextureFromFile*`
  yok; DDS küpünden yalnızca +X yüzü), PPM/PFM yazma, `ID3DXEffect` annotation'ları/struct
  parametreleri/`SetStateManager`/parameter block'lar, ps.1.x `tex` için `D3DTTFF_PROJECTED` bölmesi.

## render_a bağlantısı (CDirect3DDevice9Wrapper → D3D9MDevice)

1. Motor derlemesinde `<d3d9.h>`/`<d3dx9.h>` yerine `d3d9m_names.h` + `d3d9m_d3dx.h` içerilir
   (ör. `native/compat/include/d3d9.h` kabuğu, `-Inative/d3d9metal/include`), `libd3d9metal.a`
   + Metal/QuartzCore/CoreGraphics/ImageIO framework'leri bağlanır.
2. `d3d_device_wrapper.h` **değişmeden** derlenir (`make wrapcheck`: hem bağımsız hem
   `-include native/compat/win32types.h -fshort-wchar` ile). `IDirect3DDevice9* m_pDevice`
   artık `D3D9MDevice*`; `FlushStates`/state buffering yolu aynen çalışır.
3. `d3d_shell.cpp`: `Direct3DCreate9(D3D_SDK_VERSION)` mevcut (`CreateD3D9Ex` yolu
   `GetProcAddress` kullandığı için mac'te doğrudan `Direct3DCreate9`'a düşmeli). Pencere katmanı
   `NSWindow` + `CAMetalLayer` oluşturup `CreateDevice`'tan önce `D3D9MSetPresentationLayer(layer)`
   çağırır (HWND bir Cocoa view değil). Pencere boyutu değişince `Reset` + `drawableSize`.
4. `.fx` efektleri: `LTEffectImpl`, `lteffectshadermgr`, render_b `EFFECT_SHADER_MACRO`, drawsprite,
   drawpolygrid… **değişmeden** çalışır (`ID3DXEffect` gerçek arayüz; `struct ID3DXEffect;` ileri
   bildirimi uyumlu). `.psh`: `ltpixelshadermgr` → `D3DXAssembleShader` → `CreatePixelShader` değişmeden.
   Gerekenler (compat sahibinin işi): `d3dx9.h`, `d3dx9shader.h`, `d3dx9effect.h`, `d3dx9tex.h`,
   `d3dx9math.h` kabukları → `#include "d3d9m_d3dx.h"`; `TCHAR` = `char` (MBCS) olmalı
   (`D3DXAssembleShader((const TCHAR*)…)`).
5. DTX yükleme yolu `D3DXLoadSurfaceFromMemory` (UploadRTexture/ConvertTexDataToDD) ile çalışır
   (aynı format → kopya). URL dokuları `D3DXCreateTextureFromFileInMemoryEx`, ekran görüntüsü
   `D3DXSaveSurfaceToFile(JPG)` / `D3DXSaveSurfaceToFileInMemory` hazır.
6. Shader ısıtma (R15, `patches/.../common_init.cpp`): `d3d_Init` sonunda
   `PrecompileShaderKeys("~/Library/Caches/CombatArms/d3d9m_keys.bin")` (yoksa veri kökündeki
   `d3d9m_keys.bin` tohumu; `CA_SHADER_KEYS` ezer), tam `d3d_Term`'de `SaveShaderKeys(...)`.
   `make ENGINE_RENDERER=d3d world-test` iki koşuyu tek bir taze `D3D9M_SHADER_SALT` ile yapar (OS
   shader önbelleği soğuk koşuyu sıcak gösteremez) ve zamanı değil sayıları denetler
   (`D3D9MStats::precompiledShaders`, `ffShaderCompiles` = bir çizimin istek üzerine derlediği sabit
   fonksiyon fonksiyonları): soğuk koşuda ön-derleme 0 ve kareler gerçekten derler (her biri ≥1 ms);
   sıcak koşuda `d3d_Init` ≥1 fonksiyon ön-derlemiş, kareler 0 sabit fonksiyon fonksiyonu derlemiş
   ve en kötü kare <50 ms olmalı. `build/d3d9m_keys.bin` paket tohumu olarak kullanılabilir.
   `make engine-window` anahtarlarını kendi dosyasına (`build/engine-window-keys.bin`) kaydeder.
   Efekt geçişlerinin (.fx, ps.1.x) pipeline'ları da kaydedilir: özel aşamalar nesneyle değil
   fonksiyonlarının kimliğiyle (MSL kaynağı + giriş noktası, `customStageIdent`) anahtarlanır, yerini
   aldıkları sabit fonksiyon aşamasının anahtarı pipeline anahtarına girmez; arka plan işi kaynağı
   `d3dx_fxlib` kayıt defterinden kendisi derler (test k2 `fxprewarm`). Cihaz oluşturulurken her
   biçim için birer blit (tampon→doku, doku→doku, mip) kodlanır: sürücü blit programını ilk
   kullanımda çizim karesinin içinde derliyordu. `UpdateTexture` D3D9 gibi kaynağın kirli bölgesini
   kopyalar (kilitlenen dikdörtgenler, `AddDirtyRect`; kirli bölgesi olmayan kaynak bütün kopyalanır).

## Test sonuçları (M2 Pro, `make test`: 226/226, `MTL_DEBUG_LAYER=1` temiz)

| Test | PNG | Doğrulanan |
|---|---|---|
| a) 2D UI | `tests/out/a_ui.png`, `a_ui_gamma_inverted.png` | DXT5 `LOGO.DTX` 1:1 LINEAR + alfa karışımı: 65536 pikselin hepsi CPU çözüm+karışımına ≤3 fark; BPP_32 `BG_START.DTX` birebir; TFACTOR tonlama; %50 alfa; 1 piksellik satır/sütun kenarları; CW çizilir/CCW elenir; fan; çizgi; Gouraud; ters gamma rampası: pencere modunda saklanır ama sunulan görüntü = arka tampon, tam ekranda (`Reset` Windowed=FALSE) Present'te uygulanır (R3) |
| b) lightmap + sis | `b_lightmap_fog.png` | aşama0 tex×diffuse, aşama1 ×lightmap (TEXCOORDINDEX 1, R5G6B5 lightmap, AUTOGENMIPMAP taban dokusu), vertex LINEAR sis (sol) vs tablo sis (sağ) CPU referansına ≤18 |
| c) ışıklandırma | `c_lighting.png` | yönlü + noktasal ışık, malzeme, specular, emissive: CPU'da hesaplanan D3D ışık denklemine ≤10 (çoğu ≤3) |
| d) vertex blending | `d_vertexblend.png` | 2 matris (XYZB1), 3 matris (XYZB2), indeksli 4 matris (XYZB4+LASTBETA_UBYTE4, palet indeksleri 10–13): CPU'da harmanlanan köşe konumları kaplanıyor, harmanlanmamış konumlar boş |
| e) RTT/stencil/custom | `e_rendertarget_texture.png`, `e_rtt_stencil_custom.png` | doku RT'ye çizim + kısmi Clear, RT'den büyük DS ile derinlik testi, 1:1 örnekleme, StretchRect ½, ColorFill, derinlik testi, stencil maske (daire içinde şeritler), özel MSL gri tonlama (c0 ağırlıkları), pixel shader replacement (ters renk) |
| g) aşama op'ları | `g_texture_ops.png` | 25 op/argüman/değiştirici hücresi formüle ≤2; alpha test GREATER/EQUAL; doku matrisi (satır-3 ötelemesi); PROJECTED; BUMPENVMAP (V8U8); texgen CAMERASPACEPOSITION |
| f) stres | `f_stress.png` | 10128 çizim/kare (8000 DrawIndexedPrimitiveUP, 2000 UP fan, 125 dinamik VB DISCARD/NOOVERWRITE grubu) |
| h, i, j | — | D3DX matematik, IDirect3D9 + CAMetalLayer Present, anahtar ön-derleme |
| rhwz | `k_rhw_depth_range.png` | Viewport MinZ 0.1 / MaxZ 1 altında XYZRHW dörtgenleri: z 0 ve z 0.05 çiziliyor (D3D9 önceden dönüştürülmüş köşeleri derinlik aralığıyla kırpmaz), z 0.5 çiziliyor, z 1.5 kırpılıyor, z 0 ZENABLE + LESSEQUAL ile temizlenmiş derinliğe karşı geçiyor (5 kontrol) |
| k) D3DX efektleri | `k_saturate.png`, `k_blackandwhite.png`, `k_gblur.png`, `k_bloom.png`, `k_jitter.png`, `k_nightvision.png`, `k_refract.png` | Gerçek `.FX` metinleri `D3DXCreateEffect`'e verilir, oyunun `CShaderMgr`/drawprim çağrı sırası (sahne = `BG.DTX`, RT1–3 = W/4). Her pass GPU girdisinin geri okunuşundan CPU'da hesaplanan D3D9 referansıyla **tüm piksellerde** karşılaştırılır: SATURATE (point, maks. hata 0), BLACKANDWHITE (SRCALPHA karışımı, 0), GBLUR P0–P3 (bilinear 4 örnek, dikey/yatay gauss, DXT5 odak maskesiyle birleşim, ≤1), BLOOM DownSample (+smoothstep vurgu alfası)/GlowH/GlowV (7 örnek)/FinalComp (≤1), JITTER (bilinear/wrap gürültü, ≤2), NIGHTVISION (point/wrap gürültü ×10, ≤3), REFRACT (vertex declaration, `SetMatrixTranspose` matrisleri, kare görüntüsü + normal haritası kırılması, ≤1). Ayrıca: XYZRHW köşelerin efekt VS'ini atlaması, `End()`'in durumları geri yüklemesi, pass'in dokunmadığı cull durumunun korunması, `const` parametre varsayılanı, `FindNextValidTechnique`, MultiplyBlend (FF pass), bilinmeyen/eski efekt metninin reddi, CRLF/boşluk duyarsız tanıma |
| l) ps.1.x | `l_screenglow.png`, `l_blurshadow.png`, `l_envbumpmap.png` | `D3DXAssembleShader(.PSH metni)` → `CreatePixelShader` → port otomatik bağlı; SCREENGLOW Σcᵢ·tᵢ ve BLURSHADOW (`def c0` uygulama sabitini ezer) 4096 piksel ≤1; ENVBUMPMAP: bump normali × 3×3 matris, göz vektörü q'larda, yansıma küp yüzü, `mul_x2`, alfa = c0.a·v0.a — iki farklı normal iki farklı yüze, hata 0 |
| review (R1/R14/R2/R16/R18) | `r14_invariance.png`, `r2_lodbias.png`, `r2_lodbias_effect.png` | D32/D24X4S4/D15S1 derinlik için sunulmuyor, D24S8/D24X8/D16 sunuluyor, R8G8B8 doku yok; REF cihaz tipi sorgularda HAL gibi, `CreateDevice(REF)` NOTAVAILABLE, SW yok; hiç temizlenmemiş yeni D24S8: z 0.99 LESS geçer, stencil EQUAL 0 tüm pikseller / EQUAL 1 sıfır; kare 2'de Clear(ZBUFFER\|STENCIL) sonrası EQUAL 1 → 0 piksel; 48×48 dalgalı ızgara (perspektif, döndürülmüş): taban geçişi + ışıklı/texgen ve sis/doku matrisi varyantları `ZFUNC EQUAL` ile %100 kaplama (M2 Pro'da değişmezlik öznitelikleri olmadan da eşleşiyor; öznitelik bunu garanti eder); LOD bias 0/−1/+1/−2 → mip 2/1/3/0, +0.5 LINEAR mip → iki seviyenin yarısı, küp haritada 0/−1, SATURATE.FX efekt portunda (Desat 1) 0/−1/+1 → mip 2/1/3; `D3DCREATE_MULTITHREADED`: ikinci iş parçacığı çizilen dokuyu yeniden kilitleyip (GPU kullanırken komut akışından blit) doku/dinamik VB oluşturur, 300 kare × 16 çizim — kilit kapatılınca Metal "A command encoder is already encoding" ile çöküyor, kilitle doğru; atomik AddRef/Release |
| m) D3DX doku | `m_screenshot.{png,bmp,tga,jpg}`, `m_texture_alpha.png` | PNG (alfa) → `D3DX_DEFAULT` 128×64 + saydam dolgu, `NONPOW2` 100×60 birebir; JPG blok renkleri; DDS DXT1 3 mip bayt-bayt (`D3DX_FROM_FILE`), DDS A8R8G8B8 → BOX mip zinciri; `D3DXLoadSurfaceFromMemory` → R5G6B5/A4R4G4B4 yuvarlama, 2:1 LINEAR, alt dikdörtgen + renk anahtarı, DXT5 kodla/çöz (≤4); arka tampon ekran görüntüsü PNG/BMP/TGA kaydet → geri yükle birebir, JPG ortalama hata <3, `SaveSurfaceToFileInMemory(JPG)`, `SaveTextureToFile(PNG)` düz alfa korunur |

**Performans** (1024×768, offscreen, M2 Pro): stres testi ~460–500 FPS; CPU ~200 ns/çizim
(UP çizimler, kopya dahil); her çizimde aşama/blend/doku değişimiyle ~0.5 µs/çizim; 4 pipeline,
kare başına 1 render pass, halka tepe ~1.5 MB/kare, ~4 tampon yeniden adlandırma/kare. Soğuk MSL
derleme ~55 ms/fonksiyon (seri) / ~9 ms (paralel ön-derleme), sıcak önbellekte ~0.03 ms.

## Sonraki adımlar

* Gerçek `render_a`/`render_b` derlemesi: compat'ta `d3d9.h`/`d3dx9*.h` kabukları, `d3d_shell` için
  CAMetalLayer bağlama; efektleri oyunun gerçek çağrı akışında (OnEffectShaderSetParams,
  RenderTargetMgr, SnapshotCurrentFrame/UploadCurrentFrameToEffect) görsel olarak doğrulama.
* Pencere modunda görsel doğrulama (ekran kilidi açıkken), MSAA (gerekirse), MTLBinaryArchive ile
  pipeline önbelleğinin diske yazılması, clip plane'ler (`[[clip_distance]]`).
