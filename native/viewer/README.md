# caviewer — native Metal model görüntüleyici (Aşama 2)

Combat Arms `.LTB` modellerini ve `.DTX` dokularını Wine'sız, arm64 + Metal ile çizer.
Gelecekteki `render_a` Metal arka ucunun (d3d9metal) temel taşlarını içerir.

## Derleme / çalıştırma

```sh
cd native/viewer
make                       # build/caviewer  (Apple clang, C++17 + Obj-C++)
make samples               # samples/*.png üretir (headless)
G="/path/to/CombatArms/Game"

./build/caviewer "$G/GUNS_M_PV_AR/ANI_AR_M4A1_SH.LTB" --list            # parça/doku/animasyon listesi
./build/caviewer "$G/GUNS_M_PV_AR/ANI_AR_M4A1_SH.LTB" --anim reload \
    --time 1.0 --pvpos 0.3,-0.6,1.15 --png out.png --size 1280x800    # offscreen PNG
./build/caviewer "$G/CHARS_M_BODY/CM_BODY_ALPHATEAM_KI.LTB" \
    --attach "$G/CHARS_M_FACE/CM_FC_ALPHATEAM_KI.LTB" --anim I_info      # pencere
./build/caviewer --dtx2png "$G/GUNS_T_PV_AR/PV_AR_M4A1.DTX" m4.png      # DTX -> PNG
```

Önemli seçenekler: `--anim AD|NO|none`, `--time SN`, `--clamp`, `--blend AD --wset upper`
(ağırlık seti ile ikinci animasyon), `--attach MODEL` (iskeleti node adıyla paylaşan ek model:
el + silah), `--tex dosya | IDX=dosya | PARÇA=dosya` (`@K:` önekiyle K. ek model),
`--hands`, `--no-attr`, `--no-children`, `--lod`, `--hide PARÇA`,
`--shade tex|color|normal|weights`, `--cull none|back|front`, `--alphatest`, `--wire`,
`--yaw/--pitch/--dist/--fov/--target`, `--pv`/`--pvpos X,Y,Z` (birinci şahıs kamera),
`--rgba` (BC'yi CPU'da çöz), `--exit-after N` (pencere modu duman testi).

Pencere tuşları: **Space/→** sonraki animasyon, **←** önceki, **↑/↓** hız, **P** duraklat,
**, .** kare adımı, **T** gölgeleme modu, **W** tel kafes, **C** cull, **R** kamera sıfırla,
fare sürükle = yörünge, tekerlek = yakınlaştır, **Esc** çık.

## Modüller

| Dosya | İçerik |
|---|---|
| `ltb.{h,cpp}` | `ltb.py`'nin C++ portu: header/alloc, piece/LOD, rigid/skeletal (render-direct + matrix palette, reindex)/vertex-anim mesh, node ağacı, weight set, child model, animasyon (4 sıkıştırma tipi), socket, anim binding, v18. 2475 oyun modelinin tamamı ayrıştırılıyor (65 RS + 6 "tagged" FX dosyası model değil). |
| `anim.{h,cpp}` | `transformmaker.cpp` eşleniği: keyframe çifti + yüzde, pos lerp, quat slerp, kök node'a anim çevirisi, `MNODE_ROTATIONONLY`, global = parent × local, palet = global × inv(bind); weight set ile ikinci katman (2.0 = additive); child model animasyonları (ör. `ST_M_CHILD.LTB`, 1504 anim) node adıyla eşlenir. |
| `dtx.{h,cpp}` | DTX başlığı (CA sırası: W/H, sonra Version=-5; BPP `m_Extra[2]`, ofset 26), mip zinciri, CPU BC1/2/3 + BPP_32 çözücü. |
| `attr.{h,cpp}` | ATTRIBUTES/*.TXT okuma: TwoFish (CryptMgr anahtarı, `MacPort/tools/cafish` kodu) — gevşek dosyalar "almost" düzeninde (16-bayt hizalı önek şifreli, kuyruk düz), REZ içindekiler "stream" düzeninde; ButeMgr ayrıştırıcı; skin çözücü. |
| `renderer.{h,mm}` | Metal: runtime MSL (`newLibraryWithSource`), GPU skinning (palet buffer, 4 ağırlık), derinlik, yönlü ışık, 4×MSAA, BC1/BC2/BC3 + BGRA8 dokular, 3 kare uçuşta, offscreen hedef + ImageIO PNG. |
| `main.mm` | CLI, doku atama, kamera, NSWindow + CAMetalLayer görüntüleyici. |

## Doku eşlemesi (araştırma sonucu)

LTB parçası yalnızca doku **indeksi** taşır (`LOD.textures[0]`); dosya adları oyunun
`ObjectCreateStruct::m_SkinNames[]` dizisinden gelir:

* **WEAPONS.TXT** `[WeaponN]`: `PVModelNormal` → `PVSkinN`, `HHModel` → `HHSkinN`.
  `"Hands"` yer tutucusu karakterin `HandsSkin`'i ile, `PV_L_ARM/PV_R_ARM` ise
  `TEXTURES\8xNone.dtx` ile değiştirilir (`ClientWeapon.cpp`).
* **MODELBUTES.TXT** `[ModelN]` (oyuncu): skin 0 = `UpperSkin0`, 1 = `LowerSkin0`,
  2–4 = takım/klan işareti (varsayılan `MARKS.TXT [TeamMark] TeamName0`),
  5+ = `AdditionalSkinsN` (`ADDITIONALSKINS_BASEINDEX=5`). Diğer modeller/`[HandN]`/`[FaceN]`: `SkinN`.
  `RenderStyleN` → LOD'un `renderStyle` indeksi (TRANSPARENT/ALPHA → alpha test olarak yaklaşıklanır).
* `ANI_*` modelleri (kollar + iskelet + animasyonlar) yalnızca `PV_*` modellerinin child'ıdır;
  oyunda `PV_*` silah + `CHARS_M_HAND/*_HAND.LTB` el modeli birlikte çizilir. Görüntüleyici
  `ANI_*` için eş `PV_*` kaydını kullanır ve parça adına göre (arm/hand/object → el) tahmin eder.
* Öncelik: `--tex` > attribute dosyaları > ad sezgisi (`*_M_*` → `*_T_*` klasöründe en iyi eşleşen DTX) > dama deseni
  (sarı kare = UV (0,0)).

## Gelecekteki render_a Metal arka ucu için notlar

* **Koordinatlar:** LithTech sol-el (+X sağ, +Y yukarı, +Z ileri). D3DX LH view/projection
  (z ∈ [0,1]) Metal clip uzayıyla birebir aynı — dönüşüm/ayna gerekmez. `LTMatrix` satır-öncelikli,
  sütun vektörü (öteleme `m[i][3]`): MSL `float4x4`'e yüklerken **transpoze** edilir
  (`vm::toGPU`). D3D'nin `D3DTS_*` (satır vektörü, `_41.._43` öteleme) matrisleri ise zaten
  MSL sütun düzeniyle bellek olarak aynıdır — transpoze gerekmez; karıştırmamak gerek.
* **Sarım/cull:** D3D varsayılanı `D3DCULL_CCW` ⇒ Metal `setFrontFacingWinding:Clockwise` +
  `MTLCullModeBack` (doğrulandı: `--cull front` modelin içini gösteriyor).
* **Doku yönü:** DTX satırları yukarıdan aşağı, UV orijini sol-üst — D3D ve Metal aynı, hiçbir
  çevirme yok (`samples/m4a1_markings_closeup.png`: "PROPERTY OF U.S. GOVT" yazısı düz okunuyor).
* **BC formatları:** DXT1/3/5 → `MTLPixelFormatBC1/2/3_RGBA` (M2'de `supportsBCTextureCompression`
  = YES). `CalcImageSize` 4×4'ten küçük mipler için bloktan az bayt saklar ⇒ Metal'e yalnızca tam
  blok olan seviyeler yüklenir (veya sıfırla doldurulur). Oyun dokularının çoğu **tek mip**;
  BC için GPU'da mip üretilemez (`generateMipmaps` sıkıştırılmış formatta çalışmaz) —
  gerekirse CPU çözüp RGBA8 + mip (`--rgba`). `BPP_32` (A8R8G8B8) = `MTLPixelFormatBGRA8Unorm`.
  DXT5 alfa çoğu kostüm dokusunda speküler/env maskesi, şeffaflık değil — render style'a göre karar ver.
* **Skinning:** palet = `global × inverse(bindGlobal)` (`GetRenderingTransforms`); rigid mesh =
  tek kemik (bone effector) aynı palet; **vertex-anim mesh ise `m_CachedTransforms[boneEffector]`
  (inv-bind'siz global)** kullanır — çerçeveler bone-effector uzayında (`rendermodelpiecelist.cpp`).
  D3D blend ağırlıkları n−1 saklanır, sonuncusu 1−Σ. Render-direct bone set'leri ve
  reindex listeleri yükleme anında node indekslerine düzleştirildi ⇒ tek uber-shader yeterli.
  Node sayısı 50–60 civarı; palet `device float4x4*` buffer (setVertexBytes 4 KB sınırını aşabilir).
* **PV (birinci şahıs):** `d3d_SetReallyClose`: view = birim, `PVModelFOV`=50° (dikey),
  viewport MinZ/MaxZ = 0..0.1 (PV dünya geometrisinin önünde kalır) — Metal'de
  `setViewport` znear/zfar ile birebir.

## Bilinen eksikler

* Render style dosyaları (`RS/*.LTB`, tip 5) okunmuyor: blend/env-map/çok geçiş yok; şeffaflık alpha test ile yaklaşık.
  İkinci doku katmanı (`textures[1]`, ör. `128xPV_SpecialSpecR.dtx`) kullanılmıyor.
* Socket'e takılan modeller (3. şahıs silah, `HH*`) ve LOD mesafe seçimi yok; dünya `.DAT` ve REZ okuma yok
  (Aşama 1 kütüphaneleri hazır olunca eklenecek).
* `"Hands"` için varsayılan el dokusu MODELBUTES'teki ilk `HandsSkin0`; karakter seçimi yok (`--hands`).
* Pencere modu kilitli ekran nedeniyle görsel olarak denenmedi; yalnızca `--exit-after` ile
  120 kare/60 fps çalıştığı doğrulandı.
* Tip 9 "tagged" FX `.LTB` dosyaları desteklenmiyor.
