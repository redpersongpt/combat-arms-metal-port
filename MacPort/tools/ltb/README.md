# LTB → glTF (Combat Arms / LithTech Jupiter EX)

Saf Python 3.9 (yalnızca standart kütüphane, numpy gerekmez) araçları:

| Dosya | Görev |
|---|---|
| `ltb.py` | `.ltb` model ayrıştırıcı (header, piece/LOD/mesh, node ağacı, weight set, child model, animasyon + tüm sıkıştırma tipleri, socket, anim binding) |
| `ltb2gltf.py` | `.glb` (glTF 2.0) dışa aktarıcı + yapısal doğrulayıcı |
| `ltbinfo.py` | Model içeriğini listeler (animasyon adları, keyframe sayısı, süre, node, weight set, socket) |

## Kullanım

```sh
cd MacPort/tools/ltb
G="/path/to/CombatArms/Game"

# bilgi
python3 ltbinfo.py "$G/GUNS_M_PV_AR/ANI_AR_AK47_SH.LTB"            # özet + animasyon tablosu
python3 ltbinfo.py "$G/GUNS_M_PV_AR/ANI_AR_AK47_SH.LTB" --all      # + node ağacı, keyframe zamanları/komutları
python3 ltbinfo.py --scan "$G"                                      # tüm .ltb dosyalarını ayrıştır, özet

# tek dosya
python3 ltb2gltf.py "$G/GUNS_M_PV_AR/ANI_AR_AK47_SH.LTB" ak47.glb
python3 ltb2gltf.py "$G/GUNS_M_PV_AR/ANI_AR_AK47_SH.LTB" ak47_reload.glb --anim reload
python3 ltb2gltf.py "$G/CHARS_M_BODY/CM_BODY_ALPHATEAM_KI.LTB" body.glb --anim 'C_idle*,LC*'

# toplu
python3 ltb2gltf.py --all-dir "$G/GUNS_M_PV_AR" --out out/GUNS_M_PV_AR

# doğrulama
python3 ltb2gltf.py --validate ak47.glb body.glb
```

Önemli seçenekler:

* `--anim A,B*` – yalnızca eşleşen animasyonlar (fnmatch, büyük/küçük harf duyarsız).
* `--scale 0.0254` – LithTech birimi ≈ inç; metre için. (Varsayılan 1.0 = ham birim.)
* `--axis x|z|none` – sağ-el dönüşümü (varsayılan `x`, aşağıya bakın).
* `--no-children` – child model (ör. `ST_M_CHILD.LTB`) animasyonlarını alma.
* `--search-dir DIR` – child model aranacak klasör (varsayılan: dosyanın klasörü ve üst klasörü).
* `--lod N`, `--all-lods`, `--no-mesh`, `--no-anims`, `--no-sockets`, `--max-anims N`, `--no-anim-translation`.

## Blender'a aktarma (macOS)

1. Blender → *File › Import › glTF 2.0 (.glb/.gltf)* → dosyayı seçin.
2. İçe aktarma panelinde *Bone Dir* = "Temperance" (veya "Blender") önerilir;
   *Animation › Import Animations* açık kalsın.
3. Her LTB animasyonu ayrı bir **Action** olur. *Dope Sheet › Action Editor*
   açıp armatürü seçin ve açılır listeden animasyonu değiştirin (NLA'da
   "stash" edilmiş olarak da görünürler).
4. Socket'ler (`socket_<ad>`) kemiklere bağlı Empty nesneleri olarak gelir.
5. Keyframe komutları (ses/efekt), animasyon `extras.keyframe_strings`
   içindedir (glTF JSON'unda; Blender sürümüne göre Custom Properties'te görünebilir).

Karakter gövdeleri (`CHARS_*_BODY/CM_BODY_*.LTB`) animasyonlarını
`ST_M_CHILD.LTB` / `ST_W_CHILD.LTB` child modelinden alır (~1500 animasyon,
~70 MB). Blender'da içe aktarma yavaşsa `--anim` ile alt küme seçin.

Blender'dan geri dışa aktarma (glTF) mümkündür; `.ltb`'ye geri yazma (packer)
bu araçların kapsamında değildir.

## Format notları

* Dosya başı: 20 baytlık `LTB_Header` (tip=1, ltb sürümü 9), ardından `u32`
  model sürümü. Oyun dosyaları **25** (2314), **23** (160) ve bir adet **18**
  (`FX/WATERFALL2.LTB`) içerir. Kaynaktaki runtime sabiti 23'tür; araç zinciri
  (`tools/shared/model/model.h`) 25 yazar – D3D modelleri için 23↔25 arasında
  yapısal fark yoktur. v18'de: 14 alan alloc başlığı (anim_data yok), LOD'da
  render-priority baytı ve used-node listesi yok, animasyonlardan önce 32 baytlık
  bilinmeyen blok (atlanır).
* Stringler: `u16 uzunluk + bayt` (Korece adlar cp949).
* Node verisi: önce-sıra (preorder) ağaç; her node global bind matrisi (4x4,
  satır-öncelikli, öteleme `m[i][3]`) içerir. Lokal = `inverse(parentGlobal) * global`.
* Animasyon: her node için pos/quat (quat sırası x,y,z,w). Sıkıştırma:
  0=yok (tam float, vertex-anim bayrağı), 1=relevant (0/1/N anahtar, float),
  2=relevant_16 (pos int16/16, quat int16/32767), 3=rot16 (pos float, quat int16).
  Kök node'a animasyon başına `anim binding` ötelemesi eklenir (motor da öyle yapar).
* Mesh render objeleri: 4=rigid, 5=skeletal (render-direct bone set'leri veya
  matrix palette), 6=vertex-anim, 7=null. Vertex akış bayrakları (0x13 =
  pozisyon+normal+UV1) `d3d_utils.h` ile aynı şekilde çözülür.
  Vertex-anim meshler glTF morph target (keyframe başına bir hedef) olarak aktarılır.
* `05 xx` ile başlayan 65 dosya `RS/` altındaki **render style** dosyalarıdır
  (LTB tip 5), model değildir. `09 00` ile başlayan 6 dosya (`FX/`) uzunluk
  önekli parça (`"LTBHeader"`, `"Header"`, `"Pieces"`…) kullanan eski bir
  "tagged" konteynerdir; desteklenmez.

## Koordinat dönüşümü

LithTech sol-el (+X sağ, +Y yukarı, +Z ileri), glTF sağ-el (+Y yukarı, +Z
ileri/ön, −X sağ). Varsayılan `--axis x`: X aynalanır –
`pos (x,y,z) → (−x,y,z)`, `quat (x,y,z,w) → (x,−y,−z,w)`, matris `S·M·S`,
üçgen sarımı ters çevrilir. Böylece modelin önü glTF/Blender'ın "front"
yönüne bakar. `--axis z` Z'yi aynalar, `--axis none` ham veriyi korur.

## Bilinen sınırlamalar

* Doku dosyaları LTB içinde yok (yalnızca doku indeksi/renderstyle `extras`'ta);
  materyaller düz gri ve piece adıyla oluşturulur.
* Weight set'ler (üst/alt gövde karışımı) ve OBB'ler yalnızca listelenir.
* Tagged (`09 00`) FX dosyaları ve render style dosyaları desteklenmez.
* Süresi 0 olan çok-keyframe'li animasyonlar (ör. `prefire`) glTF için 1 ms
  aralıklarla yayılır.
