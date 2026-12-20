# cae-lobby (macOS, native arm64)

`CAE/Lobby` (Windows, MSVC, Win32 konsol uygulaması) lobi/auth emülatörünün
yerel macOS komut satırı portu. Wine gerekmez; yalnız Xcode'un `clang++`'ı ile derlenir
(Homebrew, zlib veya ek paket gerekmez).

## Derleme

```sh
cd MacPort/cae-lobby
make            # ./cae-lobby üretir
make test       # soket testleri: tests/test_accept.py (duman), tests/test_protocol.py,
                # tests/test_native_decode.py (yanıtları native istemcinin kendi yapılarıyla okur;
                # native/ derlenmemişse atlanır), tests/test_shop.py (BR mağazası, durum dosyası,
                # cüzdan / envanter seçenekleri; rastgele özel portlar)
make check      # + protokol denetimi (tools/protocol-check, aşağıda)
make gen        # üretilen dosyaları oyun başlıklarından yeniden yazar
make clean
```

Makefile olmadan tek satırda:

```sh
clang++ -std=c++20 -O2 -Wall -DNDEBUG -Isrc src/*.cpp src/handlers/*.cpp -o cae-lobby
```

## Çalıştırma

```sh
./cae-lobby [--bind 127.0.0.1] [--auth-port 10002] [--lobby-port 27016] [--data DIR]
            [--state FILE] [--config FILE] [--wallet unlimited|normal]
            [--inventory unlimited|limited] [--public-ip IP] [--log FILE] [--strict-password]
            [--single-play-min-time N]
```

| Seçenek | Varsayılan | Açıklama |
|---|---|---|
| `--bind` | `127.0.0.1` | İki sunucunun dinlediği adres |
| `--auth-port` | `10002` | Auth sunucusu portu (oyunun `CombatArms.cfg` `AuthPort` değeri ve `MacPort/app/launcher.sh`) |
| `--lobby-port` | `27016` | Lobi sunucusu portu |
| `--data` | `<binary dizini>/data`, yoksa `<binary dizini>` | BR mağaza verisinin (`master/*.json`, [data/master/README.md](data/master/README.md)) bulunduğu dizin |
| `--state` | yok (her şey bellekte, çıkışta kaybolur) | Hesap, envanter, inbox ve teçhizatın tutulduğu JSON dosyası; her değişiklikten sonra yazılır (biçim: [data/master/README.md](data/master/README.md)) |
| `--config` | yok | `lobby.ini` (`wallet`, `inventory`); yoksa varsayılanlarla yazılır |
| `--wallet` | `unlimited` | `unlimited`: GP ve NX 999,999,999, satın alma bakiyeyi düşürmez; `normal`: BR sunucusu gibi gerçek bakiye (yeni karaktere 2000 GP, 0 NX). `lobby.ini`'den önce gelir |
| `--inventory` | `unlimited` | `unlimited`: eşya sınırı yok; `limited`: BR kuralı, en çok 250 eşya. `lobby.ini`'den önce gelir |
| `--public-ip` | `--bind` (bind `0.0.0.0` ise `127.0.0.1`) | Sunucu listesinde istemciye bildirilen lobi IP'si |
| `--log` | `./cae-lobby.log` | Log dosyası (sonuna eklenir) |
| `--strict-password` | kapalı | Yalnız varsayılan şifre (admin) kabul edilir; kapalıyken her şifre geçer |
| `--single-play-min-time` | `180` | Bitmiş bir tek oyunculu oyunun (Bot Deathmatch hariç) en az süresi (sn). Daha kısa süren oyuna lobi sunucusu gibi abuse 47 döner; `0` kapatır |

Durdurmak için `Ctrl+C`.

Başlangıçta ayarları, mağaza verisini ve durum dosyasını yükler, ör.:

```
[23:39:05] [I] Config: bind=127.0.0.1 auth-port=10002 lobby-port=27016 advertised-ip=127.0.0.1 data=... state=.../state.json wallet=unlimited inventory=unlimited
[23:39:05] [I] Shop data (BR): 7658 items, 24449 products (0 not registered), shop view 4201, gift 137, hot 6, new 6, sell back 1624, gachapon 377
[23:39:05] [I] State: .../state.json loaded - 1 account(s), 8 inventory item(s), 0 inbox product(s)
[23:39:05] [I] [#1] Waiting for connection (127.0.0.1:10002) . . .
```

Uygulama paketinde (`native/package/launcher.mm`) launcher cae-lobby'yi
`--state <veri kökü>/Lobby/state.json --config <veri kökü>/Lobby/lobby.ini` ile başlatır
(veri kökü `~/Library/Application Support/Combat Arms`).

### Varsayılan hesap

- Kullanıcı adı: **admin**
- Şifre: **admin**

İlk girişte oyun karakter adı ister (orijinal davranış); sonrasında lobiye geçilir. `--state`
ile karakter saklanır: sonraki girişlerde `CAR_NAuth` sonucu 1 olur ve ad ekranı gelmez.

### Oyun istemcisi ayarı

Oyunun `CombatArms.cfg` dosyasında auth sunucusu bu programı göstermelidir
(`MacPort/Client/CombatArms.cfg` zaten böyle):

```ini
[Connection]
AuthIP=127.0.0.1
AuthPort=10002
```

`AuthPort`, `--auth-port` ile verdiğiniz değerle aynı olmalıdır. Lobi IP/portu
istemciye sunucu listesiyle (AC_SERVER_LIST) gönderilir; ayrıca ayar gerekmez.

## Tel protokolü: BR istemcisine bire bir

Paket yapıları ve protokol ID'leri BR istemcisinin kendi başlıklarına göre doğrulanır
(native/PLAN_1TO1.md 2.14):

- **Kaynak.** `Source/src/Shared/{Client_Lobby,Lobby_Client,TypeDefine}.h` ve
  `GAME/Libs/DoobicClientInterface/Protocol_{Client_Auth,Auth,Base}.h`, istemcinin kendi
  özellik sayfalarının tanımlarıyla. Emülatörle üç yapı konuşur, denetim üçünü de derler:
  - **Release_BR** (başvuru): `CombatArms/VSProperties/Release_BR.vsprops` +
    `Shared/VSProperties/Contents_BR.vsprops` (`_USE_EAC` dahil). Üretilen ID, ad ve düzenler
    bundan gelir.
  - **Final_BR**: `Final_BR.vsprops` + `Contents_BR.vsprops`, dağıtılan Engine.exe/CShell.dll
    (Wine istemcisi). `_FINAL`, `__FINAL`, `_ENABLE_XIGNCODE`, `CHECK_MODULE_INTEGRITY`,
    `ENABLE_SECURE_*` ekler; `NOT_CHECK_MODULE_INTEGRITY`/`DISABLE_SECURE_*` yoktur.
  - **native**: `native/mk/contents.mk`, yani `_USE_EAC` olmadan Release_BR (EasyAntiCheat
    port edilmedi).

  Bir yapının sahip olduğu her ID emülatörde aynı değerle bulunmalı ve her tel yapısının düzeni
  üçünde de aynı olmalıdır. Yalnız bazı yapılarda olan ID'ler hata değildir, listelenir:
  `CL_ANTIHACK` yalnız `_USE_EAC` ile vardır (Wine istemcisi gönderebilir, emülatör yalnız
  loglar; native istemcide yoktur).
- **`tools/protocol-check/protocol_check.py`.** Orijinal başlıkları
  `i686-pc-windows-msvc` için (MSVC x86 düzeni, 2 baytlık `wchar_t`, sistem başlığı yok)
  derler. Şunları okur ve emülatörün kendi yapılarıyla karşılaştırır:
  - `PROTOCOL_CA/AC/CL/LC` enum değerleri (IR'den),
  - her yapının düzeni (`-fdump-record-layouts-canonical`),
  - hangi yapının hangi ID'yi taşıdığı (`Init()` içindeki `SetID`),
  - değişken boyutlu yapılar (`SetCount`).

  Karşılaştırma için her emülatör yapısı `static constexpr std::int32_t ID` taşır. Kontroller:
  - `sizeof(cae) == sizeof(oyun) + 8` (emülatör yapısı CMsge MSGHEAD'i de içerir),
  - dizi ve iç içe yapılar açılmış hâlde her ilkel elemanın ofseti ve boyutu,
  - aynı ofsetteki alan adları (Macar önekleri yok sayılarak),
  - çıplak gönderilen 16 baytlık yanıtlar.

  `check --dll .../Game/CShell.dll`, istemcinin gönderdiği her yapının satır içi `Init()`'ini
  (ID + Win32 boyutu) dağıtılan ikilide arar. `make check-protocol`, `../Client/Game/CShell.dll`
  varsa bunu otomatik yapar.
- **Üretilen dosyalar** (`make gen`; `make check` eskimişlerse hata verir):
  - `src/protocol_ids.hpp`: BR ID enum'ları,
  - `src/protocol_names.inc`: log adları,
  - `src/wire_layout.hpp`: derleme anında boyut `static_assert`'leri,
  - `tests/wire_win32.json`: testlerin kullandığı Win32 ofsetleri.
- **Gönderim boyutu.** Her yanıt BR lobi sunucusunun gönderdiği boyutla gider
  (`Source/src/Servers/server_UC`). Bu, ya yapının tamamıdır (`m_nResult` 0 olsa da) ya da
  `SetCount()`/`SetMessageSize()` olan yapılarda başlık ile dizinin kullanılan kısmıdır.

Orijinal CAE'ye göre düzeltilenler:

| Yapı / ID | CAE | BR istemcisi |
|---|---|---|
| `CA_NAUTH` | 8996 baytlık Valofe `CA_NAuth` | 866 baytlık `CA_NAuthEx` (`m_szNexonID[33]`); şifre artık gerçekten `m_szPassword`'den okunuyor |
| `CA_CharCreate` | 54 (EU `CA_CharCreateEx`) | 46 |
| `CAR_ErrorMsg` | `std::u16string` alanları | 1058 bayt, sabit diziler |
| `CLR_CharLogin` | 172 (`_CouponExchange`, `_LEVELUP_EX_`) | 148; `m_ftCreateDate` 24 bayt kaymıştı |
| `_CHANNEL_INFO` | 90 | 94 (`_CHANNEL_PROPERTY m_dwRoomUserLimit` = 16) |
| `CLR_RoomCreate` (B18) | 24 bayt gövde | 816 bayt, `_ROOM_VOICE_CHANNELS` sıfır |
| `CL_RoomCreate` | `m_dwRestrictItem[3]` + boyuttan tahmin | 129 bayt, tek `m_dwRestrictItem` |
| `CLR_SinglePlayEnd` (B29) | çıplak 16 bayt | 76 bayt: lobi sunucusunun `SinglePlayRoomEnd` mantığı (aşağıda) |
| `CLR_ChannelUserInfo` | `m_dwCount` eksik | `SetCount` başlığı tam |
| `CAR_CharCreate`, `CLR_ChannelList`, `CLR_ServerList` | kırpılmış | tam yapı |
| `CLR_Mode`, `LC_Chat` | tam yapı | `SetCount` / `SetMessageSize` boyutu |
| `CL_WORD_FILTER..CL_MGM_CLIENT_MSG` | +2 (`CL_SA_MIGRATION`) | BR değerleri |
| `LC_WHISPER..LC_MGM_UPDATE_MISSION_INFO` | -1 | BR değerleri (`LC_UPDATE_CHANNEL_PROPERTY` var) |

`CL_SINGLE_PLAY_END` cevabı (`CUserProcess::SinglePlayRoomEnd` ve
`CDBProcess::H_UserSinglePlayResult`, veritabanı olmadan):

- Ön koşullar: tek oyunculu oda dışında (`ERD_SINGLE_PLAY_NOT_CREATE_ROOM`) ya da süren
  oyun yokken (`ERD_SINGLE_PLAY_NOT_PLAY`) sunucu `SendFailResponse` ile cevap verir: sıfır
  yapı, `m_nResult` 0, `m_nReason` = `ERR_ACCESS << 16 | ayrıntı`. `CL_SINGLE_PLAY_START` de
  oda dışında ve oyun sürerken (`ERD_SINGLE_PLAY_ALREADY_PLAY`) aynı şekilde reddedilir.
  Emüle edilmeyenler: oyun bilgisi yükleme (hep yüklü), mod yöneticisinin oda ayarı denetimi
  ve bilet eşyası denetimi.
- Bilet: emüle edilen envanterde tek oyunculu jeton yok, bu yüzden kullanılan bilet 0'dır.
  Sunucu da öyle yapar: `-1` gelen bilet envanterde bulunmayınca 0 olur.
- Minimum süre: bitmiş ama çok kısa süren oyun abuse 47 alır. Süre Bot Deathmatch için
  `((goal-1)/max_player)*7` sn, diğer modlarda 180 sn'dir. Bu denetimi geçen Bot
  Deathmatch'te öldürme (ve ölüm) sayısı hedefle sınırlanır: `min(kill, goal)`.
- Çıkış ya da abuse: yalnız abuse, bilet ve kalan ödül sayısı gönderilir; yapının geri kalanı
  sıfırdır.
- Bitmiş oyun: zaman rekoru gönderilir (SCOP kazanınca oyun süresi, BDM'de sınırlanmış
  öldürme başına süre; hedef 0 ise 0). Rank 0'dır ve ödül yoktur (`-1`, istemcinin kendi
  "ödül yok" değeri).
- İşlenen her bitiş oyunu temizler (`ClearCurSinglePlayRoomInfo`); ikinci bir
  `CL_SINGLE_PLAY_END` `ERD_SINGLE_PLAY_NOT_PLAY` alır.
- `CL_GAMEROOM_RETURN` (`CUserProcess::RoomReturn`): süren tek oyunculu oyunu da bitirir
  (`ClearCurSinglePlayRoomInfo`; bilet, ödül sayısı ve kayıt yok) ve varsayılan
  `CLR_GameroomReturn` (sonuç 1) ile cevap verir. İstemci bunu `CL_SINGLE_PLAY_END` göndermeden
  oyundan çıktığında yollar: başarısız başlatma, boşta atılma, tek oyunculu saymadığı bir oyunun
  Esc çıkışı. Oyun yokken çok oyunculu odanın RID'i gerekir: `ERD_ROOM_INDEX` (kanal yoksa
  `ERD_CHANNEL_INDEX`) ile `SendFailResponse`. Bu cevap olmadan oyun açık kalıyor ve sonraki
  `CL_SINGLE_PLAY_START` "Server error (252)" alıyordu.

## Mağaza (BR), inbox ve envanter (WP-LSHOP)

Mağaza BR lobi sunucusunun mantığını (`Source/src/Servers/server_UC/LobbyServer`:
`UserProcess.cpp`, `UserProcess_ProductActivation.cpp`, `CharacterInventoryManager.cpp`,
`DBProcess*.cpp`) ve veritabanı yordamlarını (`data/procs/*.sql`) C++ ile, veritabanı olmadan
uygular. Veri: `data/master/*.json` (BR `CBT_*` tabloları, [data/master/README.md](data/master/README.md)).
Kod: `src/shop.cpp` (katalog), `src/handlers/shop_lists.cpp`, `purchase.cpp`, `store.cpp`,
`inventory.cpp`, `src/product_activation.cpp`, `src/user_state.cpp` (durum dosyası).

- **Listeler.** `CL_SHOPVIEW`, `CL_GIFTTYPE`, `CL_HOTITEMS`, `CL_NEWITEMS`, `CL_SALEITEMS`,
  `CL_SELLBACK_PRICE`, `CL_PRODUCT_PRICE`, `CL_SALE_BLOCK`, `CL_SALE_UNLOCK`,
  `CL_FIRST_BUY_PRODUCT`: sürüm `CBT_TableVersion`'dan; sunucu gibi kullanıcı başına son
  gönderilen sürüm tutulur, güncel istemci yalnız sürümü (sayı 0) alır. `CL_LIMITED_SALE_*`
  boş (BR'de sınırlı satış yok), `CL_ONE_PLUS_ONE_INFO` 47 olay (hepsi 2020'den önce bitmiş).
- **Satın alma** (`CL_CHAR_ITEM_PURCHASE`, `CUserProcess::ItemPurchase`): ShopView, ürün,
  satış türü, rütbe, kiralık eşyanın zaten kiralanmış olması, kalıcı eşya, envanter sınırı,
  bakiye denetimleri ve BR hata kodları (`ERD_RENT_ALREADY_RENT`, `ERD_PERMANENT_ITEM_EXIST`,
  `ERR_NOT_ENOUGH_MONEY`, `ERD_NOT_ENOUGH_CASH`, `ERR_NOT_ENOUGH_INVENTORY` ...).
  - GP ürünleri (kiralık ve kalıcı) doğrudan envantere gider (`BuyPrimitiveProduct_Gp`,
    `ActivateItem`: sahip olunan eşyanın süresi uzar); GP ikmal kutuları `_GachaPop`
    (`CBT_ShuffledIndex`, `CBT_GachaTurn`) ile açılır.
  - NX ürünleri inbox'a gider (`cbp_character_buy_product`; ShopEvent ek ürünü dahil);
    cevap varsayılan `CLR_CharItemPurchase` + `CLR_CharCash`.
- **Inbox** (`CL_CHAR_STORE` sayfalı liste, `CL_CHAR_STORE_ITEM_USE` etkinleştirme,
  `CL_SELL_INBOX_PRODUCT`): `_to_item(s)`, `_to_product(s)`, `_to_gp_only`, `_to_exp`;
  ikmal kutuları (eşya / ürün / çift, HiSec anahtarı) kazandıklarını inbox'a koyar ve
  `LC_ItemGiftNotice` gönderir.
- **İkmal kutusu içerikleri.** Bir kutu yalnız tam bir olasılık tablosuyla (toplam 10000) açılır
  ve satılır. Tablo yoksa etkinleştirme `ERR_STORE_ITEM_DB_USE_FAIL` (istemcide "(67)", reason
  `0x30043`) alır, kutu inbox'ta kalır (BR sunucusu böyle bir kutuya hiç cevap vermezdi).
  `data/master` (Ekim 2023 yedeği) dışında iki kaynak daha vardır, ikisi de
  `MacPort/tools/all_items/recover_gacha.py` ile ikinci BR yedeğinden (`DB2/COMBATARMS`,
  `DB2/COMBATARMS_LOG`, 2024-03-01 tam yedekleri) üretilir; `data/master`'da tablosu olan bir
  kutu her zaman kendi tablosunu kullanır:
  - `data/extra/CAE_GachaponInfo_Item.json`: Ekim 2023 verisinde olmayan 11 kutunun özgün
    tablosu (MYST-Bronze/Silver/Gold Item, MYST-LVCKY BAG 1/5..5/5, MYST-Hisec Case (GP),
    MYST-Cosmetic, MYST-Function).
  - `data/extra/CAE_GachaponInfo_Product_FromLog.json`: iki yedekte de tablosu olmayan
    MYST-Eternal Weapon, MYST-Eternal Gear ve MYST-Hisec Case (NX) için BR sunucusunun açılış
    kaydındaki (`CBT_CharacterActivateProductLog`, 4369 / 2054 / 353 açılış) ödüller, görülme
    oranlarıyla. Bu bir tahmindir: kayıtta kimsenin kazanmadığı ödüller yoktur (Good-Turing
    tahmini %1,6 ile %2,8). Kayıt, tablosu olan kutularda tabloya uyar (MYST-Hisec Case (GP),
    14973 açılış, TVD 0,009). Dosya silinirse bu üç kutu yine tablosuz sayılır.
  Hâlâ tablosu olmayan kutular (MYST-Weapon 3.0, Myst-Gear 3.0 ve eski etkinlik kutuları,
  `data/extra/CAE_AllItems_Skipped.json`) mağazada görünmez.
- **Envanter.** `CL_CHAR_ITEM` (süresi dolanlar silinir), `CL_CHAR_EQUIP_INFO`,
  `CL_CHAR_ITEM_EQUIP` / `_RELEASE` (`EquipItem` / `ReleaseItem` kuralları), `CL_CHAR_ITEM_EXPIRE`
  (geri satış ve atma, `CalcTotalSellGP`), `CL_CHAR_ITEM_PERIODFINISH`,
  `CL_CHAR_INVENTORY_ITEM_USE`. `CL_EXTEND_ITEM` BR'deki gibi `ERD_INTERNAL` döner
  (`RenewalItemList` boş).
- **Fonksiyon eşyaları** (`CL_CHAR_INVENTORY_ITEM_USE`, `CUserProcess::InventoryItemUse`): ad
  değiştirme, ad rengi (`cbp_user_nickname_color_change`), ad arka planı (`_Name_BG_`,
  `cbp_user_nickname_background`; `CL_CHAR_INFO` çerçeve / arka planı taşır), rütbe ve ülke
  kamuflajı (`COVER_MARK`, `cbp_set_fake_rank_mark` / `_nation_mark`, cevap
  `CLR_SET_FAKE_RANK_MARK` / `CLR_SET_FAKE_NATION_MARK`, amblem 1..`CBT_FakeMarkInfo` sınırı),
  nişangâh rengi, yüz / cinsiyet, varsayılan silah değişimi, sayaçlı ve süreli eşyalar. Durum
  dosyasında `CBT_User_NickName_Background` ve `CBT_UserFakeMark` olarak saklanır. Tek oyunculuda
  çalışmayanlar ve nedeni: klan eşyaları (klan yok, `ERR_CLAN_NOT_JOIN`), Elite Moderator (odadan
  atılacak başka oyuncu yok), Country Code Change (BR sunucusunda kapalı,
  `ERR_ACTIVATE_BLOCK_ITEM`), 5-Shot Case (Bingo etkinliği emüle edilmiyor), Combat Dice (Combat
  Marble etkinliği emüle edilmiyor).
- **Hediye.** Tek oyunculuda alıcı yoktur: `CL_CHAR_ITEM_GIFT` denetimlerden sonra
  `ERD_NOT_FOUND_NICKNAME` alır (plan L21). `CL_SYNC_ITEM`: bekleyen faturalama eşyası yok.
- **Cüzdan** (`wallet`, varsayılan `unlimited`): GP/NX/ön ödemeli 999,999,999 gösterilir,
  satın almalar hiçbir şey düşürmez (`CBT_User.Money` değişmez). `normal` BR'nin gerçek
  bakiyesidir.
- **Envanter sınırı** (`inventory`, varsayılan `unlimited`): BR sunucusu 250 eşyada durur
  (`CheckItemCount`); `unlimited` bu denetimi kaldırır. `CLR_CharItem` en çok 250 eşya taşır;
  fazlası 3'erli `LC_IvenItemSupply` mesajlarıyla gelir (istemci `CItemListMgr::BuyItem` ile
  ekler), varsayılan / takılı / bağlı eşyalar ilk 250'ye konur. İstemci tarafı (native port
  kullanıcı seçeneği, `native/patches/.../ScreenXMLInven.cpp.patch`, `XMLRoulettePopup.cpp.patch`):
  `CA_UNLIMITED_INVENTORY=1` iken envanter sayacında "/250" ve kırmızı uyarı yoktur, gümüş
  jetonun 250 eşya denetimi atlanır. Launcher bu değişkeni `lobby.ini`'den ayarlar.
- **Testler.** `tests/test_shop.py` (protokol düzeyinde, yukarıdakilerin hepsi);
  `native/tests/autotest/e2e/shop_run.sh` (native istemciyle uçtan uca: kiralama + takma,
  NX satın alma + inbox etkinleştirme, istemci ve cae-lobby yeniden başlatıldıktan sonra
  envanter ve cüzdan, 308 eşyalık envanterle giriş ve bir kiralama daha).

## Orijinalden diğer farklar

- Win32/Winsock yerine POSIX soketleri (`SO_REUSEADDR`, `SIGPIPE` yok sayılır).
- TCP çerçeveleme: tek bir `recv()` yerine birikimli okuma. Bölünmüş ya da birleşmiş mesajlar
  doğru ayrılır. 1 saniye tamamlanmayan mesaj bağlantıyı kapatır. Aynı `c_client` önce auth,
  sonra lobi portunda kabul edildiği için alım durumu her bağlantı başında sıfırlanır; auth
  bağlantısından kalan baytlar lobi akışının başına eklenmez.
- `wchar_t` (Windows'ta 2 bayt, macOS'ta 4 bayt) → `char16_t`; tüm paket yapıları
  bayt bayt aynı (yukarıdaki denetim).
- spdlog/fmt yerine C++20 `<format>` tabanlı küçük logger (`src/log.hpp`).
- RCDATA kaynakları (CAE'nin `ITEMS.TXT` / `SHOP_ITEM_LIST*.TXT`) yerine `data/master/` altındaki
  BR tabloları (JSON).
- Bir istemci ayrıldıktan sonra program kapanmaz; yeni bağlantı bekler
  (oyun yeniden bağlanabilir). Akış yine tek istemcilidir:
  auth kabul → kimlik doğrulama → lobi kabul → lobi döngüsü.
