# bak2json: BR veritabanı yedeğinden master veri (SQL Server olmadan)

`DB/COMBATARMS.bak` ve `DB/COMBATARMS_LOG.bak` (BR, Ekim 2023, SQL Server 2022 disk biçimi
`dbi_version 957`) dosyalarını doğrudan okur ve cae-lobby'nin çalışma zamanında kullandığı veriyi
yazar (PLAN_SINGLEPLAYER S2, WP-SPDATA). Yalnız Python 3.9+ standart kütüphanesi gerekir; `--check`
istemci denetimleri için `clang` (cafish'i derlemek için) ve `MacPort/Client/Game/ATTRIBUTES.rez`.

```sh
cd MacPort/tools/bak2json
make extract   # = python3 bak2json.py extract   -> MacPort/cae-lobby/data/{master,procs}
make check     # = python3 bak2json.py --check   (uyuşmazlıkta çıkış kodu 1)
make test      # birim testleri + gerçek yedeklerle entegrasyon testleri
python3 bak2json.py info                  # yedek, sayfa ve tablo özeti
python3 bak2json.py dump CBT_GradeInfo    # bir tabloyu JSON satırları olarak yazar (--log-db: LOG veritabanı)
```

Varsayılan yollar: yedekler `<repo>/DB/`, yoksa ana checkout'un `DB/`'si (worktree'den çalışırken;
`.bak` dosyaları git'te değil) ya da `BAK2JSON_DB_DIR`; istemci `<repo>/MacPort/Client/Game/ATTRIBUTES.rez`,
yoksa ana checkout'unki. Seçenekler: `--db`, `--log-db-path`, `--out`, `--attributes`, `--no-client`,
`--gzip-over BYTES` (varsayılan: hiç sıkıştırma yok).

## Çıktı (`MacPort/cae-lobby/data`)

| Yol | İçerik |
|---|---|
| `master/<Tablo>.json` | COMBATARMS'ın `master`/`state` sınıfı tabloları, satırlarıyla (161 dosya) |
| `master/log/<Tablo>.json` | COMBATARMS_LOG'un master tabloları (başarımlar vb., 8 dosya) |
| `master/schema.json` | İki veritabanının **bütün** tablolarının şeması (sütun, tip, NULL, default, index, check, sınıf, satır sayısı) |
| `master/manifest.json` | Kaynak `.bak` SHA-256'ları, her tablonun sınıfı/satır sayısı/dosyası/SHA-256'sı, her prosedürün dosyası/SHA-256'sı |
| `procs/<ad>.sql`, `procs/log/<ad>.sql` | Prosedür ve view metinleri (COMBATARMS 320 P; LOG 60 P + 1 V), UTF-8, orijinal satır sonları (CRLF) |

Boyut: 552 dosya, 7.9 MB düz metin (en büyükleri `CBT_ProductInfo.json` 2.1 MB,
`CBT_MystChoiceBonusRewardTable.json` 1.7 MB); hepsi gzip ile ~1.4 MB eder (git de nesneleri sıkıştırılmış
saklar). Satır başına bir JSON satırı olduğu için veri değişiklikleri git'te küçük diff olur; bu yüzden
varsayılan sıkıştırmasızdır. Tablo dosya biçimi ve tip kuralları: `MacPort/cae-lobby/data/master/README.md`.

Çıktı belirlenimcidir: aynı yedeklerden iki çalıştırma bayt bayt aynı dosyaları verir (test edilir). Yeni
çalıştırma, önceki manifest'te listelenip artık üretilmeyen dosyaları siler; dizindeki başka dosyalara
(ör. `master/hidden_pairs.json`) dokunmaz.

### Tablo sınıfları

| Sınıf | Anlamı | Satırlar |
|---|---|---|
| `master` | Statik oyun verisi (katalog, ödüller, etkinlikler, görevler …) | yazılır |
| `state` | Sunucunun global çalışma durumu (`CBT_GachaTurn`, `CBT_HiSecTodayCount`, `CBT_NXGradeCurrentNo`, `CBT_SeasonalRanking`, `CBT___AccessEntryLock`, `CBT_UserAdvertise` …): başlangıç değeri olarak | yazılır |
| `user` | Oyuncu başına satırlar (BR test hesapları: kullanıcı adı, şifre, e-posta, IP/MAC/HWID, takma ad …) | **yazılmaz** (gizlilik); şema `schema.json`'da, satır sayısı yine doğrulanır |
| `log` | Log tabloları (LOG veritabanının çoğu, `*Log*` adlı tablolar) | **yazılmaz**, şema var |

Kural `export.classify()`'dadır: önce `STATE_TABLES` listesi (adı `CBT_User` ile başladığı halde oyuncu
sütunu olmayan `CBT_UserAdvertise` burada: `cbp_ad_request`'in sunucu çapındaki okuma imleci); adı `Log`/`LogNN` ile biten → `log`;
`CBT_User*`/`CBT__User*` ya da oyuncu/klan/makine sütunu (`oidUser`, `strNexonID`, `NickName`,
`MacAddress`, `HWID`, `IP`, `ClanID` …) → `user`; LOG veritabanında yalnız `CBT_Achieve*`,
`CBT_BlockCommandList`, `CBT_LocalInfo_LOGDB` (+ boş `CBT_SA_MigrationInfo`, `CBT_LobbyServerName`) master.
Sonuç: COMBATARMS 152 master + 9 state + 120 user/log tablo; LOG 8 master + 74 log. Test: her `user`
tablosunda oyuncu/klan/makine sütunu var (ya da `USER_TABLES`'ta); ad kuralı tek başına bir tabloyu saklamaz.

## `--check` denetimleri

Her denetim, belgelenmiş "bilinen fark" listesinde olmayan her farkta başarısız olur; listedeki bir fark
artık oluşmuyorsa uyarı verir. Bugünkü sonuç: **6 denetim, 0 başarısız, 0 uyuşmazlık**.

1. **Satır sayıları.** Her iki veritabanının her tablosunda çözülen satır = `sysrowsets.rcrows`
   (COMBATARMS 281 tablo / 163 dolu / 201,369 satır; LOG 82 / 22 / 1,453). Prosedür sayıları da yazılır.
2. **`CBT_ProductInfo` = istemci `SHOP_ITEM_LIST.TXT` + `SHOP_ITEM_LIST_RENTAL.TXT`.** 24,449 ürün
   (20,492 + 3,957), kimlik kümeleri eşit; 249,878 alan karşılaştırılır (SaleType, Price, SalePrice, BonusGP,
   ItemNum, ItemNo/ConsumeType/Period 0..ItemNum-1, ActivationUnlock, InboxGift). Bilinen farklar:
   - 6 ad: veritabanı karakter kaybetmiş (14760 `Caldeirão`→`Caldeirao`, 14765 `Infância`→`Infancia`,
     15036/15037/100004045/100004117 U+00A0 → `?`).
   - 3877/3878 "Hero Pack": veritabanı ItemNum 1'in ötesinde iki yuva daha doldurmuş (9006, 4016).
   - Bilgi: `CBT_ProductInfo_ShopView` 4,201 ürün, istemci `Shopview=1` 4,487, ortak 4,029 (çalışma
     zamanında `CL_SHOPVIEW` sunucunun listesini gönderir).
3. **`CBT_ItemInfo` ↔ istemci ItemInfo.** İstemci listesi `CItemInfoMgr::Init` gibi kurulur (aile sırası,
   ilk boşlukta durma, `ConvertItemNo`/`ConvertWeaponItemNo` ile ItemNo, yinelenen ItemNo'da ilk kazanır):
   4,406 öğe. Veritabanı: 3,829 öğe + 3,829 kiralık ayna (ItemNo + 100000000, birebir). 3,813 öğe ortak;
   593 yalnız istemcide (BR olmayan öğeler, bilgi); 16 yalnız veritabanında (bilinen liste:
   3007-3009, 5097-5099, 6004-6007, 8232, 8370, 8373, 8662-8664); ItemType farkı yalnız 7152 (istemci 16
   BACKPACK, veritabanı 15 CLASSKIT). Her ürünün verdiği her ItemNo `CBT_ItemInfo`'da (FK). Bilgi: istemcinin
   tanımadığı öğeyi veren ürün öğeleri 8232, 8662-8664, 100003007-100003009.
   - Not: planın "CBT_ItemInfo istemcinin 3,829 kaydını kapsıyor" cümlesi tam doğru değil: 3,829 veritabanının
     kiralık olmayan öğe sayısıdır; ilişki yukarıdaki gibidir.
4. **`CBT_GradeInfo` = `LEVELS.TXT [LevelExp]`.** 61 derece; `Experience_i = MaxExp_i + 1` (son derece
   `MaxExp` = 2,100,000,000), `MinExp_{i+1} = MaxExp_i + 1`.
5. **Ödül/referans sütunları.** master/state tablolarında adında `ProductID` geçen her sütun
   `CBT_ProductInfo`'ya, `ItemNo` geçen her sütun `CBT_ItemInfo`'ya bakmalı (`-1`/NULL = yok): 109 sütun,
   49 dolu tablo, 274,238 referans, kırık 0.
6. **İzlenen çıktı güncel.** `data/master` ve `data/procs` yeni bir çıkarımla bayt bayt aynı.

## Okuyucu (`mssqlbak.py`) nasıl çalışır

- **MTF kabı.** `TAPE/SFMB/SSET/VOLB … SFMB/ESET` blokları (16-bit XOR başlık sağlaması doğrulanır);
  SQL Server veri akışları VOLB ile kapanış SFMB arasında. `SSET`'ten yedek seti adı ve yazım tarihi.
  Yazılım sıkıştırmalı yedek reddedilir.
- **Sayfalar.** 512 bayt hizalı tarama; başlık mantıklı ve **sayfa sağlaması** (CHECKSUM, bayrak 0x200)
  tutan sayfa kabul edilir (COMBATARMS 3,018 / LOG 572 sayfa sağlamalı). Sağlamasız 4+4 tahsis sayfası
  (BCM/IAM) yapısal denetimle ve başka sayfayla çakışmıyorsa kabul. Bir sayfanın içinde başlığa benzeyen
  baytlar (7+4) ve bilinmeyen dosya kimlikleri (LOG'da 2) reddedilir. Yedek sonunda yeniden kopyalanan
  tahsis sayfalarında (26+26) LSN'i büyük olan kazanır. PFS "tahsisli" biti kapalı sayfalar (45 / 1)
  çözülmez.
- **Kayıtlar.** FixedVar: null bitmap, değişken ofset dizisi, complex sütunlar; forwarding stub → forwarded
  kayıt; ghost kayıtlar atlanır. Kayıt sonunda saklanmayan değişken sütun, null biti kapalıysa boş
  değerdir (`''`), NULL değil (prototip bunu NULL okuyordu: ör. `CBT_HiSecEvent.Desc`,
  `CBT___HottimeRegister.Description`).
- **LOB.** Inline root (max tipleri), row-overflow işaretçisi, text pointer; DATA ve INTERNAL parçaları
  gerçek veriyle doğrulandı (613 satırlık `cbp_character_info` iki seviyeli ağaçta; prototip bunu
  okuyamıyordu). SMALL_ROOT ve LARGE_ROOT_YUKON düzenleri belge bilgisinden, bu yedeklerde yok.
- **Katalog.** `sysallocunits`, `sysrowsets`, `sysrscols`, `syscolpars` bilinen düzenle okunur; sonra her
  sistem tablosu kendi `syscolpars` + `sysrscols` satırlarıyla genel olarak çözülür ve bu dört tablo iki
  yoldan karşılaştırılır. Kullanıcı sütunu ↔ fiziksel sütun eşlemesi `rscolid = colid` (dropped ve
  uniquifier sütunları dışarıda). Satır sırası: clustered tabloda B-tree yaprak zinciri (anahtar sırası,
  zincir tam ve döngüsüz olmalı), heap'te tahsis (sayfa/slot) sırası; yani orijinal sunucunun `ORDER BY`'sız
  `SELECT`'te gördüğü sıra.
- **Tanımlar.** `sysobjvalues` metni karakterler sığıyorsa cp1252, sığmıyorsa UTF-16LE saklıyor
  (COMBATARMS'ta 255 + 65 prosedür); NUL baytına göre ayrılır. Default ve CHECK tanımları `schema.json`'da.

Bağımsız doğrulama (geliştirme sırasında, tekrar üretilebilir): prototipin CSV'leriyle 163 tablonun 161'i
birebir aynı (kalan 2: GUID yazımı ve yukarıdaki boş-dize düzeltmesi); proje şemasıyla (`Source/src/DB/
COMBATARMS/Schema Objects`) 272 tablodan 259'unun sütun/tip/NULL bilgisi aynı (13'ü BR'de değişmiş);
320 prosedürden 293'ü proje metniyle (boşluk normalize) aynı, 23'ü BR'de değişmiş, 4'ü projede yok.

## Sınırlar

Desteklenmez (BakError ile durur): sıkıştırılmış/şifreli yedek, ROW/PAGE sıkıştırmalı rowset, sparse
sütun, torn-page-detection sayfası, `xml`/`sql_variant` kullanıcı sütunu, metadata-only eklenmiş NOT NULL
sütun (default'u `sysrscols`'ta). Yedeğin log kısmı yeniden oynatılmaz; tutarlılığın kanıtı satır sayılarının
`rcrows`'a eşit olmasıdır. `char`/`varchar`/`text` sütunu harmanlamasının kod sayfasıyla çözülür; tanınan
tek harmanlama BR'ninki (`SQL_Latin1_General_CP1_CI_AS`, id 872468488 → cp1252). Başka harmanlamalı bir
sütunun değeri BakError verir (tahmini kod sayfasıyla sessizce çözülmez). Bu tipte sütunu olan master
tablolar (`VISMS_GameList.ServiceCode`, LOG'da `CBT_SA_MigrationInfo.saID`/`migrationCode`) boştur.

## Kullanılmayan kaynaklar (PLAN_SINGLEPLAYER 2.6)

- `DB2/*`: eksik katalog (24,449 ürünün yalnız 11,386'sı).
- `DB/VISMS.bak`, `DB/SQLQuery31.sql`: faturalama, gereksiz.
- `Source/src/DB/{EU_Dev,RU_Dev}` patch'leri (2012-13, BR değil); `Post-Deployment` tohum betikleri.
- `MacPort/Client/Game/ATTRIBUTES.rez.bak`: Shopview'u kurcalanmış kopya (kahin olarak kullanılan
  `ATTRIBUTES.rez`, Aralık 2024).
- CAE `MacPort/cae-lobby/data/{ITEMS,SHOP_ITEM_LIST,SHOP_ITEM_LIST_RENTAL}.TXT.compressed`: başka istemci
  sürümü (20,391 ortak ürün kimliğinden yalnız 4'ü aynı öğeye denk geliyor); WP-LSHOP siler.
- Hiçbir yerde olmayanlar: `GamePlayCustomize.cfg`, `MMRCalculateParameter.cfg`; boş tablolar
  `CBT__GradeReward`, `CBT_ExpRankReward`, `CBT_ProductInfo_SaleTag`, `CBT_ProductInfo_LimitedSale`,
  `CBT_AchieveReward` (şemaları ve 0 satırlık dosyaları yine yazılır).

## Yedekler

`.bak` dosyaları git'te değil (`.gitignore: *.bak`) ve bu çıktının tek kaynağı. Repo dışında bir kopyası
tutulmalı (ör. `cp -c DB/*.bak <yedek dizini>/`). Beklenen SHA-256 (manifest'te de var):

```
53b7b8a7ac405a678757f00c76fefedd8e933836460d9401811c6ef254171179  COMBATARMS.bak      (27,508,736 B)
676ce2c87b07a1d97a35dfa2a2a6770b673e320e2c2ce63be44e2fafe68f6b18  COMBATARMS_LOG.bak  (7,479,296 B)
```

Prototip (`MacPort/tools/bak2json_proto`, `SPAD/md/*`) bu araçla değiştirildi ve silindi.
