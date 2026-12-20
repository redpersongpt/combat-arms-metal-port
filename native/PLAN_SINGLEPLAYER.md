# Combat Arms native: tek oyunculu tam oyun planı (PLAN_SINGLEPLAYER)

Bu belge `PLAN_1TO1.md`'nin devamıdır. O plan native istemciyi Cabin Fever'da oynanabilir 1:1 hale getiriyor (M1-M5). Bu plan ise tek bir kullanıcının **yalnız tek oyunculu** oynayacağı tam oyunu tarif ediyor: her mod, mağaza, envanter, ilerleme ve ileride kullanıcıyla birlikte yazılacak bot kontrolü.

Plan salt okunur bir incelemeyle hazırlandı (2026-10-06). Girdiler beş okuyucu haritası (modlar, AI, lobby, veri, ekranlar) ve bir eleştirmen geçişiydi; eleştirmenin düzeltmeleri okuyucu bulgularının önüne konuldu. Kullanıcının isteği üç maddedir:
- oyunu yalnız tek oyunculu oynayacak;
- sunucu gerekip gerekmediğine bu plan karar verecek;
- ileride oyundaki botları kendi koduyla yönetmek istiyor (bu belge yalnız kancanın tasarımını verir, kodu daha sonra birlikte yazılacak).

| Kısaltma | Yol |
|---|---|
| `SRC` | `Source/src/CombatArms_UC/CombatArms` |
| `G` / `E` | `SRC/GAME` / `SRC/ENGINE` |
| `SV` | `Source/src/Servers/server_UC` |
| `SH` | `Source/src/Shared` |
| `DBP` | `Source/src/DB/COMBATARMS/Schema Objects/Schemas/dbo` |
| `CL` | `MacPort/cae-lobby/src` |
| `DS` | `Services/DServer` |
| `NT` | `native` (bu belgedeki göreli yolların kökü) |
| `GCS` | `G/ClientShellDLL/CombatArms/CBAGameClientShell.cpp` (UTF-16LE; satır numaraları `iconv -f UTF-16LE -t UTF-8` sonrası) |

### Mevcut durum (2026-10-06)

- **Native istemci.** Gerçek giriş ekranını çiziyor, cae-lobby'ye giriş yapıyor ve karakter oluşturmaya ulaşıyor (3D model çiziliyor).
  - Cabin Fever SCOP yüklemesi aynı dalda ilerliyor (AI sense recorder ve render block düzeltmeleri).
- **Launcher.** `package/launcher.mm` cae-lobby'yi `--auth-port 10002` ile otomatik başlatıyor, istemci çıkınca bir izleyici süreçle durduruyor. `package/build_app.sh` cae-lobby ikilisini ve `data/`'yı bundle'a kopyalıyor.
- **cae-lobby.**
  - ~250 CA/AC/CL/LC kimliğinden ~25-30'unu cevaplıyor; kalanlar `default: Skipping protocol` ile cevapsız düşüyor (`CL/client.cpp:1764`).
  - Kalıcılık yok: her girişte karakter yeniden oluşturuluyor.
  - Tek bir "god" hesap var: GM tipi (`client_type::master`), 1e9 GP/NX, rank 65.
  - Mağaza verisi başka bir istemci sürümünden geliyor (CAE/Valofe). `CL_SHOPVIEW` boş cevaplanıyor, bu yüzden istemci büyük olasılıkla hiçbir ürünü satışta göstermiyor.
- **Veri.** BR `DB/COMBATARMS.bak` MSSQL olmadan okunabiliyor.
  - Prototip ayrıştırıcı (`md/{mssql,bakdump,lob,parsebute}.py`) 281 tablonun hepsini çözdü: 163 dolu tablo, 201,369 satır (`md/cab/*.csv`) ve 319 prosedür metni (`md/procs/*.sql`). Her tabloda satır sayısı `rcrows` ile eşit.
  - Hem prototip hem çıktılar geçici dizinde. `.bak` dosyaları git'te değil (`.gitignore:44 '*.bak'`).

---

## 0. Karar özeti

### 0.1 Sunuculara gerek var mı? Karar: hayır

Orijinal sunucu kümesi kurulmayacak ve çalıştırılmayacak: AuthServer, LobbyServer, LaunchServer, DServer, DBDaemonServer, BroadcastServer, ClanHQ, VISMS faturalama ve MSSQL. Oyun iki yerel parçayla eksiksiz çalışır:

1. **cae-lobby.** Uygulamanın içinde gelir, launcher onu otomatik başlatır ve yalnız `127.0.0.1` üzerinden dinler. Auth, Lobby ve (yeni) Launch rollerini tek süreçte üstlenir.
   - Mantığı orijinal LobbyServer kodundan ve BR prosedür metinlerinden port edilir.
   - Statik oyun verisi BR veritabanı yedeğinden bir kez çıkarılır; kullanıcının durumu yerel bir SQLite dosyasında tutulur.
2. **İstemci sürecindeki oyun sunucusu.** Motorun in-process `CServerMgr`'ı ile `Object.dylib` (oyun kuralları ve AI) birlikte çalışır.
   - Orijinal istemci Training, Bot Training, BDM ve SCOP'u zaten böyle barındırıyordu.
   - Diğer bütün modlar aynı süreçte, ikinci bir Object varyantıyla (`ObjectDS.dylib`) ve AI botlarla barındırılır.

Kullanıcı ayrı bir şey başlatmaz: uygulamayı açar, oynar ve kapatır. "Sunucu" denebilecek tek parça cae-lobby'dir ve uygulamanın bir parçasıdır.

### 0.2 Kararlar

| # | Karar | Gerekçe |
|---|---|---|
| **S1** | Orijinal sunucu yok, MSSQL yok. | Bkz. 1.5. |
| **S2** | **Statik veri bir kez çıkarılır.** BR `DB/COMBATARMS.bak` ve `COMBATARMS_LOG.bak` → `MacPort/tools/bak2json` → git'te izlenen `MacPort/cae-lobby/data/master/*.json`, `data/procs/*.sql` ve kaynak SHA-256 içeren `manifest.json`. Çalışma zamanında yalnız bu JSON okunur. Açılışta `ATTRIBUTES.rez` ile tutarlılık denetlenir. | Çapraz denetimler tutuyor: `CBT_ProductInfo` = `SHOP_ITEM_LIST` + `RENTAL` (24,449 ürün), `CBT_ItemInfo` istemcinin 3,829 ItemInfo kaydını kapsıyor, `CBT_GradeInfo` = `LEVELS.TXT`. Yaklaşık 40 ödül tablosunda kırık referans yok. |
| **S3** | **Kullanıcı durumu SQLite'ta.** Dosya `~/Library/Application Support/Combat Arms/lobby/state.sqlite`; şema kullanıcı başına `CBT_*` tablolarıyla aynı biçimde. Her handler bir transaction içinde çalışır (prosedürdeki `BEGIN TRAN` gibi). | Tek kullanıcı, sıfır kurulum. |
| **S4** | **cae-lobby mantığı port edilir.** Kaynak LobbyServer `HCL_*` / `DBProcess*` ve BR prosedür metinleri; C++ fonksiyonları prosedür adını taşır (`cbp_character_create`, `cbp_Character_SinglePlay_Result` …). Tel yapıları Release_BR boyutlarıyla bayt bayt aynı (PLAN_1TO1 WP-EMU). | Prosedürle satır satır karşılaştırılabilsin. |
| **S5** | **Mod sınıfları.**<br>**A, 1:1 tek oyunculu:** Training, BTRN, BDM ×7 harita, SCOP ×6 harita (IFS ve CF override'ları dahil).<br>**B, uzantı:** BR'nin açtığı çok oyunculu modlar botlarla: COOP, TDM, TMM, FFA, CTF, BNT, SFM, QRT, TSV, LMS, SBT, HQM, SQM/SQM2, VWRM, ESC, VTDM, HG.<br>**C, kapsam dışı:** ESL (BR hiç açmadı), klan modları, CreditOffice/GameType 0, GMS'i eksik kombinasyonlar. | 1:1 tek oyunculu içerik sabittir; geri kalan her şey uzantıdır ve öyle işaretlenir. |
| **S6** | **İki Object varyantı.**<br>`Object.dylib`: `CLIENT_OBJECT`, bugünkü yapı; A sınıfı.<br>`ObjectDS.dylib`: `DSERVER_OBJECT` + `_SinglePlay`; bu, BR'nin dağıttığı `DS/Game/Object.lto` yapılandırmasının aynısı; B sınıfı.<br>Motor modülü maç başına seçer (B28'deki maç başına yeniden yükleme zaten var). | Tek bir hibrit Object A sınıfını bozardı: `PSTATE_INITIAL_DSERVER`, crouch-spam cezası, HackLog yazıcıları, VoteKick, PersonalLadder. `Object.lto` aynı zamanda test kahini olarak kullanılabilir. |
| **S7** | **DServer cfg dosyaları yalnız `ObjectDS` etkinken görünür.** Dosyalar: `RewardCalculateParameter.cfg`, `MVPReward.ini`, `Event.cfg`, `server.cfg`, `FreeVote.cfg`, `PersonalLadder.ini`, `RouletteTable.cfg`, `AFKDetect.cfg`, `CrouchSpamPenalty.cfg`, `ClanWarTable.ini`. Native yol çözücü B maçında `..\X` isteğini `Resources/DServerCfg/X`'e çevirir; A maçında "dosya yok" döner. | Orijinal tek oyunculu mod bu dosyalar olmadan çalışıyordu. `event.cfg` her derlemede okunuyor (AI cap olayları: `AI.cpp:1909`, `8688`), bu yüzden A'da bulunursa davranış değişir. |
| **S8** | **B sınıfı istemcinin tek oyunculu oda yolundan başlar:** single sekmesi → `CL_SINGLE_PLAY_START` → `StartGame(local)`. Native host'taki LocalDServer B modunda şunları yapar:<br>- `IsSinglePlay=FALSE` ayarlar ve `ObjectDS`'i seçer;<br>- SP SETWORLD yerine TiDServer dizisini besler: `SERVERSHELL_SETWORLD`, LaunchServer CRC'siyle `LOBBYUSERINFO`, `EVENTINIT`, `DAILYQUESTINFO` ve TiDServer konsol değişkenleri;<br>- `IServerAppHandler` olarak sonuçları toplar.<br>Ayrı bir süreç yoktur. | SP bayrağı açıkken DServer'ın kural ve ödül kodu atlanır (`TDMMissionMgr.cpp:563-580`, `1356-1362`; Coop'ta 8 dal; `Attributes\server.cfg` RoundMax 100 ile 30). Çok oyunculu istemci yolu (`STARTGAME_HOST`) `_FINAL`'de derlenmiyor. |
| **S9** | **Yerel Launch kanalı.** cae-lobby ile host arasında ayrı TCP bağlantısı, `127.0.0.1:10003` (`--launch-port`). Orijinal `SV/shared files/protocol/Protocol_Launch.h` yapıları kullanılır (`LD_GameStart`, `LD_PrepareEnter`, `DL_UserGameResult` …). cae-lobby tarafı `SV/LobbyServer/source/LaunchProcess.cpp`'den port edilir. | Lobby'nin sonuç işleme kodu 1:1 taşınır, yeni bir protokol icat edilmez. |
| **S10** | **B sınıfı ödül politikası.** Varsayılan `bot_match_rewards = dserver`: DServer formülleri (`RewardCalculateParameter.cfg`, resmi BR ExpRatio/GPRatio 1.0/1.0) ve botlar insan sayımına dahil. Seçenek: `none`. **Bu 1:1 değildir; uzantı olarak belgelenir.** | Orijinal abuse kuralları tek insanlı her maçı işaretler (`TDMMissionMgr.cpp:498-516`). 1:1 ödül mümkün değil. |
| **S11** | **A sınıfında sonuç köprüsü hiçbir şey iletmez.** | Quest/MVP/Roulette/MGM mesajları orijinal tek oyunculu modda `LT_NOTFOUND` ile düşüyordu (`serverde_impl.cpp:3432-3438`). |
| **S12** | **Sunucu tick hızı.** A sınıfı orijinal 33 ms throttle'ı korur (`clientshell.cpp:416-432`). B sınıfı DServer gibi 20 Hz sabit adımla çalışır (`ServerFPS 20`, istemci kabuğu yamasıyla). Kesin karar fark testinden sonra verilir. | Dedicated motor `DE_SERVER_COMPILE` sabit 20 Hz döngüde çalışıyor (`servermgr.cpp:1216-1257`). |
| **S13** | **Hesap.** Tek yerel hesap, **normal hesap tipi** (GM değil), şifre isteğe bağlı. Başlangıç `cbp_character_create` ile aynı: 2000 GP, eşyalar 20/24/0/7/4007/7001, derece-0 ödülleri 18136/18137 inbox'a. Tanrı modu cüzdan yalnız `--sandbox-wallet` ile. | GM tipi spectator modunu, kick düğmelerini ve "M" rozetini açıyor. |
| **S14** | **Tek zaman tabanı.** Varsayılan kullanıcının yerel saat dilimi (gün başı yerel 00:00). `time_zone=America/Sao_Paulo` BR sadakati verir. Testler için `--now` / `CA_LOBBY_NOW`. | Günlük sıfırlamalar (`UserContext.cpp:1174-1186`) ve süre bitimi aynı saate bakmalı. |
| **S15** | **Etkinlikler gerçek tarihlerle değerlendirilir.** BR yedeğindeki bütün takvimler 2017-2023 arasında bitmiş, yani etkinlikler kapalı; bu son sunucu durumuyla aynı. Tarihten bağımsız sistemler açık (tutorial, silah ve koleksiyon görevleri). | Sadakat ve kapsam. Sanal takvim sonraya bırakılır, isteğe bağlı. |
| **S16** | **Bot kontrol kancası.** Kalıcı parça host'ta (motor çalıştırılabiliri). Maç başına yüklenen Object içinde yalnız ince bir adaptör olur. Kontrolör bağlı değilken davranış orijinalin aynısıdır. Uygulama T5'te kullanıcıyla yapılır. | Object.dylib her maç yeniden yükleniyor (B28); plugin'e verilen işaretçiler bir sonraki maçta geçersiz kalır. |
| **S17** | **Navigasyon.** Önce navigasyon verisi olan dünyalar: 7 BDM, 9 PvE, 2 SQM. Kalan 47 dünya için çalışma zamanında AIVolume enjeksiyonu önce bir BDM haritasında kanıtlanır, sonra çevrimdışı bir üreteç yazılır. Uzantıdır. | Enjeksiyon doğrulanmadı: lite nesne oluşturma yolu belirsiz, tipli hacimler gerekiyor. |
| **S18** | **Çok oyunculu oda sekmesi orijinal hata yanıtıyla reddedilir.** B modları single sekmesinde listelenir: `GameRoomButeMgr::GetModeList` yaması, `LocalBotModes` konsol değişkeni, varsayılan açık. | En az istemci değişikliği. |

### 0.3 Kullanıcının vermesi gereken kararlar

1. **B maç ödülleri (S10).** `dserver` (varsayılan, uzantı) mı, `none` mı?
2. **NX cüzdanı.** Seçenekler:
   - 0 ile başlamak (1:1; Gold tek oyunculu bilet NX ile satıldığı için alınamaz),
   - sabit bir başlangıç miktarı,
   - `sandbox`.

   Not: 1:1 tek oyunculu ilerleme yavaştır. Günde en çok 5 ödüllü sonuç alınır, ödüller inbox ürünü olarak gelir, oynayarak görev veya başarım ilerlemez.
3. **Saat dilimi (S14).** Yerel mi, BR mi?
4. **Portekizce sunucu metinleri.** Kapsam: `CBT_String` 30 kayıt, derece ödül mesajları, HiSec mesajları. Çevrilsin mi?
5. **Etkinlik takvimi (S15).** Kapalı kalsın mı (varsayılan), yoksa belirli bir dönem yeniden mi oynatılsın?
6. **Fireteam'de müttefik bot.** Orijinalde yok, boyutu XL. İstenir mi?
7. **47 navigasyonsuz harita.** Üreteçle açılsın mı (uzantı), yoksa yalnız navigasyonu olan haritalar mı oynansın?

---

## 1. Mimari

### 1.1 Bileşenler

```
CombatArms.app
├── launcher (package/launcher.mm)
│     ├── posix_spawn → cae-lobby  --auth-port 10002 --launch-port 10003
│     │                            --data  Resources/cae-lobby/data
│     │                            --state <AppSupport>/lobby/state.sqlite
│     │                            --log   <AppSupport>/Log/lobby.log
│     └── exec → CombatArms (istemci)
│
├── cae-lobby  (ayrı süreç, yalnız 127.0.0.1)
│     ├── Auth   CA_/AC_  ◄──────────── istemci (DoobicClientInterface)
│     ├── Lobby  CL_/LC_  ◄──────────── istemci
│     ├── Launch LD_/DL_  ◄──────────── host LocalDServer        [yeni, :10003]
│     ├── master/*.json   (salt okunur; bak2json çıktısı)
│     └── state.sqlite    (kullanıcı durumu)
│
└── CombatArms süreci
      ├── motor host (NT/engine/sys/mac, süreç boyunca kalıcı)
      │     ├── localhost/  LocalDServer: TiDServer + LaunchServer rolü,
      │     │               IServerAppHandler, modül ve cfg kökü seçimi   [B sınıfı]
      │     └── botctl/     BotControlRegistry: plugin dylib + Unix soket [T5]
      ├── CShell.dylib      istemci oyun kodu, UI, HUD
      └── in-process CServerMgr
            └── Object.dylib (A) veya ObjectDS.dylib (B)   ← maç başına yüklenir
                  ├── mission manager'lar, AI (CAIObject/CAIHuman), CBotRosterMgr
                  ├── botctl adaptörü (ince; host'a tablo kaydeder)
                  └── sptest kancası (yalnız CA_AUTOTEST=1)
```

### 1.2 Süreçler, portlar, dosyalar

| Öğe | Değer | Sahibi |
|---|---|---|
| Auth portu | `127.0.0.1:10002` (karar K4; `CombatArms.cfg [Connection]`) | var |
| Lobby portu | cae-lobby'nin `AC_SERVER_LIST`'te bildirdiği port | var |
| Launch portu | `127.0.0.1:10003`; host bağlanır, kopunca yeniden bağlanır | WP-LCORE (sunucu) / WP-LOCALHOST (istemci) |
| Master veri | `Resources/cae-lobby/data/master/*.json` + `manifest.json` | WP-SPDATA |
| Kullanıcı durumu | `<AppSupport>/lobby/state.sqlite`; her açılışta döner yedek (5 kopya) | WP-LCORE / WP-PKG |
| Lobby ayarları | `<AppSupport>/lobby/lobby.ini`: `time_zone`, `bot_match_rewards`, `start_nx`, `sandbox_wallet` | WP-LCORE |
| DServer cfg seti | `Resources/DServerCfg/` (yalnız B maçında görünür) | WP-SHELL / WP-PKG |
| Server modülleri | `Game/Object.dylib` (A), `Game/ObjectDS.dylib` (B) | WP-SHELL |
| Bot plugin | `CA_BOT_PLUGIN=<dylib>` ya da yerleşik soket `<AppSupport>/botctl.sock` (0600) | WP-BOTCTL (T5) |

### 1.3 Sınıf tespiti ve modül seçimi

Kararı host verir. `StartupLocal` içinde, `CreateServerMgr`'dan önce (`E/runtime/client/src/clientshell.cpp:325-350`), `StartGameRequest.m_CreateWorldCmd` incelenir:

| Durum | Sınıf | Host'un yaptığı |
|---|---|---|
| `m_CreateWorldCmd` boş (Training: DoStartWorld, `InitGameType(0,0)`, `Attributes\Tutorial.cfg`) | A | Hiçbir şeye dokunmaz. |
| Mod 17 (BDM), 18 (SCOP), 21 (`GR_EX_MODE_BTRN`) | A | Dokunmaz. `Object.dylib`, cfg kökü yok, köprü her şeyi düşürür. |
| Diğer mod kimlikleri | B | LocalDServer akışı (1.4.2). |

### 1.4 Akışlar

#### 1.4.1 A sınıfı maç (1:1)

1. Bekleme odasında Start → `CL_SINGLE_PLAY_START` (mod, harita, hedef, oyuncu sayısı, zorluk, bilet UItemID, takım).
2. cae-lobby `SinglePlayRoomStart` doğrulamasını yapar:
   - `ModeManager.cpp:137-161`: BDM için hedef 20-60 ve 5-8 bot; SCOP için hedef 0-2 ve 1 kullanıcı.
   - Biletin geçerliliği.

   Sonra `CLR_SinglePlayStart` gönderir.
3. `OnStartSinglePlay` (`ScreenXMLWaitingRoom.cpp:6154-6192`) `CreateWorldCmd` (`SERVERSHELL_SINGLEPLAY_SETWORLD`) ve `StartGame(local)` çağırır. Host dokunmaz.
4. Sunucu: `SERVERSHELL_SINGLEPLAY_SETWORLD` → `InitGameType` (GMS MissionMode) → mission manager. BDM'de istemci botları `MID_BOT_INFO/MID_BOT_CREATE_LIST` ile ister (`BotInfoMgr.cpp:45-77`).
5. Bitiş: `MID_SINGLEPlAY_RESULT` → `CL_SINGLE_PLAY_END`. cae-lobby `CalcSinglePlayRank` ve `cbp_Character_SinglePlay_Result` çalıştırır; ödül ürünleri inbox'a girer. Ardından `CLR_SinglePlayEnd` gider ve sonuç ekranı açılır.
6. İnbox'ta bir EXP veya GP ürünü etkinleştirilince sıra şöyle: `cbp_character_activate_product__to_exp` / `_to_gp_only` → `_renew_SinglePlay` AddExp → `CheckCharacterGradeUp` → `LC_CharUpdateGrade` (`DBProcess.cpp:6225-6238`).

#### 1.4.2 B sınıfı maç (uzantı, botlarla)

1. Single sekmesinde B modu (yamalı `GetModeList`) → `CL_ROOM_CREATE` (single) → `CL_SINGLE_PLAY_START`.
2. cae-lobby modu normal mod kurallarıyla doğrular (`ModeManager` `_SetDataNormal` aralıkları). Sonra Launch kanalından host'a iki mesaj gönderir:
   - `LD_GameStart`: mod, harita, hedef, ExpRatio/GPRatio, olay oranları;
   - `LD_PrepareEnter`: ekipman sayfası, in-game eşyalar, KDR, EM, MMR, hızlı respawn.

   Ancak bundan sonra istemciye `CLR_SinglePlayStart` gider. Sıralama garantisi: host, LD verisi gelene kadar world start'ı en çok 2 s bekletir.
3. `OnStartSinglePlay` → `CreateWorldCmd`. Bu komut yamalıdır: orijinal satırların sonuna `#EXT1` işaretiyle başlayan satırlar eklenir. Bu satırlar `HostWorldInfo`'nun bugün düşen alanlarını taşır: dost ateşi, join-combat, mutation, weapon-use, perk, official, private. Ardından `StartGame(local)`.
4. Host (LocalDServer) şunları yapar:
   - `IsSinglePlay=FALSE`, modül `ObjectDS.dylib`, cfg kökü `Resources/DServerCfg`;
   - TiDServer konsol değişkenlerini uygular (`TiDServer.cpp:876-939`);
   - `m_pServerAppHandler`'ı kendisi yapar;
   - server init'ten sonra `SERVERSHELL_SETWORLD`, `EVENTINIT`, `DAILYQUESTINFO` ve LaunchServer CRC'siyle `LOBBYUSERINFO` gönderir.

   Server init sırasında `OnServerInitialized → InitGameType(0,0)` da çalışır; bu orijinal DServer'da da oluyordu.
5. Maç: mission manager ve `CBotRosterMgr`. Takımlı modlarda iki takım; FFA'da her bot benzersiz bir takım kimliği alır.
6. Bitiş: manager `OnSendGameResult` ile `SendToServerApp(USER_GAME_RESULT / USER_COOP_GAME_RESULT / USER_QRT_GAME_RESULT)` gönderir; GAME_END, HiSec, eşya kullanımı ve quest mesajları da aynı yoldan gider. Sonra:
   - LocalDServer metni TiDServer gibi ayrıştırır ve `DL_*` mesajına çevirir;
   - cae-lobby zinciri çalıştırır: `HDL_UserGameResult` → `SetCharacterUpdate_*` → `cbp_character_Info_update` → `LC_CharUpdate` (gerekirse derece atlama);
   - DL oyun sonu mesajı cae-lobby'deki tek oyunculu "oyunda" durumunu kapatır (DServer yöneticileri `MID_SINGLEPlAY_RESULT` üretmez, bu yüzden istemci `CL_SINGLE_PLAY_END` göndermez).
7. İstemci sonuç ekranını, ardından bekleme odasını gösterir. Bu adımları **Spike B1** doğrular (WP-LOCALHOST işi 1).

#### 1.4.3 Bot kontrolü (T5, bölüm 3)

Akış: kullanıcı kodu (Python/Lua ya da dylib) → host `BotControlRegistry` → maç başına kaydedilen Object adaptör tablosu → AI ilkelleri (trigger mesajları, `CAIGoalExternal`). Her şey sunucu tick'inde ve tek iş parçacığında çalışır.

### 1.5 Neden orijinal sunucular ve MSSQL değil

- **Kümenin boyutu.** En az 7 Windows süreci (Auth, Lobby, Launch, DServer, DBDaemon, Broadcast, ClanHQ), VISMS faturalama ve Nexon messenger. Hepsi MSVC/Win32 ve MSSQL'e bağlı. Tek kullanıcı için ağır ve kırılgan.
- **DServer başka bir motordur.** `DLL_Server.vcproj` (`DE_SERVER_COMPILE`, 337 dosya). Kullanmak macOS'a ikinci bir motor portu demek.
- **MSSQL.** Apple silicon'da container ya da x86 öykünmesi ister. Kullanıcı ek bileşen istemiyor (CrossOver bile reddedildi).
- **Gereken her şey çevrimdışı çıkarılabiliyor.** 163 tablo, 201,369 satır, 319 prosedür metni. Davranışın referansı LobbyServer kaynağı ve BR prosedürleri olarak kalır.
- **İstemci in-process sunucuyu zaten tasarımında taşıyor.** Bkz. SP SETWORLD, `CBAConnectionMgr.cpp:91-265`.
- **Sadakat kaybı sınırlı ve belgeli.** Gerçek kayıp yalnız çok oyunculu kuralların ağ ve sunucu zamanlaması (S12). Bu farklar test edilir.

### 1.6 Kayıtlı alternatif: yerel headless DServer süreci

B sınıfı için en yüksek sadakat şu yoldan gelir:
- `TiDServer.cpp` + `server.dll` (DE_SERVER_COMPILE) + `ObjectDS` ayrı bir yerel süreçte çalışır;
- istemci bugünkü çok oyunculu yoluyla bağlanır: `CL_GAMEROOM_UPDATE_READY` → `LC_GAMEROOM_START{127.0.0.1, port}` → `STARTGAME_CLIENTTCP`;
- cae-lobby LaunchServer'ı ve çok oyunculu oda durum makinesini öykünür.

Şimdilik seçilmedi. Gerekçeler:
- ikinci bir motor portu gerekir;
- ikinci bir süreç olur;
- LaunchServer öykünmesi gerekir.

Bot (WP-BOTS) ve navigasyon (WP-NAV) işi bu yolda da aynıdır. S12 fark testi in-process B kurallarının kabul edilemez saptığını gösterirse bu alternatif yeniden açılır.

---

## 2. Özellik matrisi

Durum kodları:
- `ÇALIŞIYOR`: native'de doğrulandı.
- `KISMİ`: bir kısmı var.
- `YOK`
- `DOĞRULANACAK`: kod var, native koşu yok.
- `DIŞI`: kapsam dışı.

### 2.1 Oyun modları

"BR açık haritalar" sütunu BR `CBT_MapOpen` tablosundan (ClearanceLevel 3, `Enable=1`) gelir. cae-lobby'nin `CL_MODE` tablosu 0-19 arası modlarda bu tabloyla bit bit aynı (eleştirmen düzeltmesi). "Nav" sütunu AIVolume içeren dünyaları listeler.

| Mod (anahtar, GameType) | Sınıf | BR açık haritalar | Sunucu yöneticisi | Nav | Bugün | İş | WP / Taş |
|---|---|---|---|---|---|---|---|
| Training (Tutorial0, 16; `TRAINING.GMS`, Map65) | A | yerel başlatma | `TutorialMissionMgr` (istemci Object'te var) | Gerekmez (AI yok) | DOĞRULANACAK. `CL_TUTORIAL_COMPLETE` cevapsız. | `Attributes\Tutorial.cfg` okunuyor mu bak. Görev bitişini çalışma zamanında doğrula (tetikleyici dizgeleri DAT'ta bulunamadı). Lobby `cbp_complete_user_tutorial`: veriye göre ilk seferde 100 EXP, 3000 GP, ürünler 15116/15117/11076. | WP-MODESA, WP-LPROG / T1 |
| BTRN (Tutorial1, 30; `TRAINING_JUNKFLEA_B.GMS`, Map2) | A | yerel başlatma | `BotTutorialMissionMgr` | JunkFlea var | DOĞRULANACAK | Tutorial botları Tutorial profilleriyle çıkmalı. `IsHostGame` tuhaflığı korunur: `CL_SINGLE_PLAY_END` "oda yok" ile reddedilir (`CBAInterfaceMgr.cpp:2136-2160`). Tutorial complete id 1. | WP-MODESA, WP-LPROG / T1 |
| BDM (Mode17, 28) | A | 2, 11, 19, 20, 28, 29, 33 | `CBotDeathMatchMissionMgr` | 7/7, patrol düğümleri dahil | KISMİ. Lobby start/end öykünüyor; rank 0, ödül yok; native maç koşusu yok. | 7 harita × 3 BotLevel. Bot spawn, 7 s BOTRESPAWN, sohbet, kill feed, öldürme sınırı, sonuç. Rank ve ödül zinciri. | WP-MODESA, WP-LPROG / T1 |
| SCOP (Mode18, 5; `SCOP_IFS` 26 Map48, `SCOP_CF` 27 Map53) | A | 13, 18, 25, 34, 48, 53 | `CCooperativeMissionMgr`, `CInfectedShipMissionMgr`, `CCabinfever2MissionMgr` | 6/6 | KISMİ. Cabin Fever bring-up 270-1 dalında. | 6 harita × 3 zorluk. Spawn tabloları, NPC yetenekleri, CF2 bitiş sineması, sonuç, rank ve ödül. | WP-MODESA / T1 |
| COOP (Mode2, 5; IFS 26, COOP_CF 27) | B | GMS: 13, 18, 25, 27, 34, 37, 48, 53, 64 (açık liste `CBT_MapOpen`'dan) | Coop ailesi (DServer ödül parçaları `ObjectDS`'te) | 9/9 | YOK (çok oyunculu oda reddediliyor) | `ObjectDS` + LocalDServer. In-game eşyalardan respawn token'ları (`LOBBYUSERINFO`). `USER_COOP_GAME_RESULT` ve `cbp_fireteam_mission/mode/coin_reward`. Müttefik bot isteğe bağlı (XL, uzantı). | WP-LOCALHOST, WP-MODES / T2c |
| TDM (Mode0, 1) | B | `CBT_MapOpen`; nav'lı: 2, 11, 19, 20, 28, 29, 33 | `CTDMMissionMgr` (istemci Object'te de var) | 7 BDM dünyası | YOK | Roster iki takımlı; bot farkında sayım; ödüller köprüden. BDM zaten TDM türevi, ilk B modu bu. | WP-BOTS, WP-MODES / T2a |
| TMM (Mode1, 2; TMM_OFFICIAL) | B | 0, 1, 7, 8, 10, 14, 19 | `CombatMissionMgr` (yalnız DServer) | 19 | YOK | Bomba taşı, kur, çöz, savun hedefleri (yeni AI hedefleri); tur içinde respawn yok; eleme sayımı botları da saysın. | WP-MODES / T2d |
| FFA (Mode3, 6) | B | `CBT_MapOpen`; nav'lı: 2, 19, 20, 28, 29, 33 | `FreeForAllMissionMgr` | BDM dünyaları | YOK | Her bota benzersiz takım kimliği (100+n); AI düşmanlık kuralı zaten takıma bakıyor (`AIStimulusMgr.cpp:1662-1668`). Öldürme hedefi. | WP-BOTS, WP-MODES / T2b |
| CTF (Mode4, 7) | B | `CBT_MapOpen`; nav'lı: 7 BDM dünyası | `CTFMissionMgr` | var | YOK | Bayrak al, taşı, geri getir, eskort hedefleri. Nesneler botu kabul etsin (`FlagItems.cpp:293`, `FlagZoneTrigger.cpp:104/273/313`). | WP-MODES / T2d |
| BNT (Mode5, 9) | B | `CBT_MapOpen`; nav'lı: 28, 29, 33 | `BountyHunterMissionMgr` | var | YOK | Casus eşyasını alma, taşıyanı avlama hedefleri. | WP-MODES / T2d |
| SFM (Mode6, 10) | B | 0, 6, 55 (lobby bitleri `EnablePlay=FALSE`'u ezer, oynanabilir) | `SnowballMissionMgr` | yok | YOK | Kartopu yükü, donma ve kurtarma. Nav için X6 gerekli. Map55'in GMS ve dünya eşleşmesini denetle. | WP-MODES, WP-NAV / T2e |
| QRT (Mode7, 11) | B | `CBT_MapOpen`; nav'lı: 2, 19, 20, 29, 33 | `QuarantineMissionMgr` | var | YOK | Host seçimi botları da kapsasın; enfekte model değişimi ve hedef setleri; `USER_QRT_GAME_RESULT`. | WP-MODES / T2d |
| TSV (Mode8, 12; TSV_OFFICIAL) | B | `CBT_MapOpen`; nav'lı: BDM dünyaları | `SurvivalMissionMgr` | var | YOK | Canlı ve takım sayımı botları kapsasın (`683-700`, `772-786`); tur içinde bot respawn yok. | WP-MODES / T2b |
| LMS (Mode9, 14) | B | `CBT_MapOpen`; nav'lı: BDM dünyaları | `LastManStandingMissionMgr` | var | YOK | FFA takım kimliği; canlı sayım (`725-785`). | WP-MODES / T2b |
| SBT (Mode10, 15) | B | 4, 7, 8, 10, 19 | `SabotageMissionMgr` | 19 | YOK | Bomba taşı ve kur hedefleri. | WP-MODES / T2d |
| HQM (Mode11, 17) | B | `CBT_MapOpen`; nav'lı: 11, 19, 20 | `HeadQuatersMissionMgr` | var | YOK | Bölge ele geçirme ve savunma hedefleri. | WP-MODES / T2d |
| SQM (Mode12, 19; Map30) / SQM2 (OverrideMode0, 20; Map38) | B | 30, 38 | `SquadMatchMissionMgr` / `SquadMatch2MissionMgr` | var: BloodMoney 641, HiredGuns2 650 AIVolume (patrol düğümü yok) | YOK | Rakip insan takımı yerine botlar; külçe toplama ve banka hedefleri. Squad AI ve oyuncu komutu zaten var (`HUDXMLAIUnit.cpp:484-551`). | WP-MODES / T2c |
| ESL (Mode13, 21) | C | BR hiç açmadı | `ESLMissionMgr` | — | DIŞI | Gizli kalır. | — |
| VWRM (Mode14, 22) | B | `CBT_MapOpen`; nav'lı: 2, 28, 29, 33 (`DEATHROOM(TR)_VWRM.GMS` yok) | `VIPWeaponRaceMissionMgr` | var | YOK | FFA takım kimliği; öldürmede bot silah adımı. | WP-MODES / T2b |
| ESC (Mode15, 23) | B | 29, 46 | `VIPEscortMissionMgr` | 29 var, 46 yok | YOK | VIP rolü bota ya da insana verilebilsin; eskort ve suikast hedefleri. `OILRIG_ESC` `Level02GameControl` arıyor, DAT'ta yok: denetle. | WP-MODES, WP-NAV / T2d |
| VTDM (Mode16, 25) | B | `CBT_MapOpen`; nav'lı: BDM dünyaları | `VIPEliminationMissionMgr` | var | YOK | VIP seçimi botları kapsasın; öldürme muhasebesi BDM'den. | WP-MODES / T2b |
| HG (Mode19, 29) | B | 58 | `HungerGameMissionMgr` | yok | YOK | Ganimet toplama ve savaş hedefleri, nav (X6). | WP-MODES, WP-NAV / T2e |
| Klan modları (ClanMode0-19) | C | klan sunucusu | Clan* yöneticileri | — | DIŞI | Tek oyuncuda klan yok. `CVTDM` anahtarı GameType'a eşlenmiyor. | — |
| CreditOffice (18) / Single (0) | C | — | yok / `SinglePlayerMissionMgr` | — | DIŞI | Oynanamaz: `office.dat` yok; bilinmeyen anahtarlar 0'a düşer. | — |

### 2.2 Barındırma altyapısı

| # | Özellik | Bugün | Hedef ve iş | Referans | WP | Boyut |
|---|---|---|---|---|---|---|
| H1 | SP SETWORLD yolu (X1) | Cabin Fever bring-up sürüyor | **A:** dokunulmaz.<br>**B:** LocalDServer tam DServer dizisini besler (S8). `CreateWorldCmd`'e `#EXT1` uzantısı; A'da host uzantıyı keser. | `CBAConnectionMgr.cpp:172-184`; `CBAGameServerShell.cpp:3023-3180` / `3379-3505` | WP-LOCALHOST | M |
| H2 | `ObjectDS` varyantı (X2) | YOK | `Object.vcproj` Final_BR tanımlarıyla ayrı bir dylib. `DSERVER_OBJECT` bloklarının in-process denetimi:<br>- antihack (`GameServerShell.cpp:4044`);<br>- legacy oyuncu güncelleme paketi (`247`; DS'de legacy kapalıyken `MID_PLAYER_UPDATE` düşer);<br>- HackLog yolları;<br>- VoteKick;<br>- PersonalLadder;<br>- CrouchSpam. | `Object.vcproj:50`, `946`, `1038`; `DS/Game/Object.lto` (kahin) | WP-SHELL | L |
| H3 | Sonuç köprüsü (X3) | YOK (sonuç metinleri `LT_NOTFOUND`) | Host'ta `IServerAppHandler`: TiDServer ayrıştırması → `DL_*` → cae-lobby `HDL_*`. A'da her şeyi düşürür (S11). | `TiDServer.cpp:1492-1690`; `LaunchProcess.cpp:140-370`, `1251-1415`; `serverde_impl.cpp:3432` | WP-LOCALHOST, WP-LPROG | L |
| H4 | Genel bot roster'ı (X4) | Yalnız BDM/BTRN | BDM kodu `CBotRosterMgr` olarak çıkarılır (BDM bayt bayt aynı kalır). Eklenecekler:<br>- iki takım;<br>- FFA benzersiz takım kimliği;<br>- genel bot öldürme kredisi (`Destructible.cpp:3813-3850`; BOTRESPAWN `TDMGameControl.cpp:453-466`);<br>- tur modu respawn bastırma. | `BotDeathMatchMissionMgr.cpp:64-724` | WP-BOTS | XL |
| H5 | İstemci bot sunumu (X5) | 11 dosyada 22 BDM/BTRN kapısı | `IsBotGameType()` / `HasBots()` yüklemi. `CreateBotInfoList` iki takımlı olur ve tek seferlik kısıtı (`BotInfoMgr.cpp:47`) kalkar. `MID_BOT_ADDED/REMOVED` alt tipleri eklenir. | `CBAInterfaceMgr.cpp:1245-1258`; `HUDXMLScoreboard.cpp:598`, `1151`, `1798`; `CharacterFX.cpp:226-265` | WP-CLIENTBOT | M |
| H6 | AI navigasyonu (X6) | 18 dünyada AIVolume, 16'sında AINodePatrol | Önce enjeksiyon spike'ı, sonra üreteç: tipli hacimler (stairs/ledge/jump), AIRegion, patrol halkaları. Diğer modların GMS'i `[AIStartNodeList]` taşımadığı için düğümler aynı dünyanın `_B.GMS` dosyasından okunur. | `AIPathMgr.cpp:113-129`, `515-550`; `AIMovement.cpp:288-290`; `AIVolume.h:456-805` | WP-NAV | XL |
| H7 | Mod ve harita listesi (X7, düzeltilmiş) | Açık bitler BR ile aynı; 64 satır, map 39 eksik | Yalnız varsayılan ve resmi sütunlar `CBT_MapOpen`'dan üretilir. Bugünkü kusurlar:<br>- 2, 3, 40, 42, 45'te bit 20;<br>- 31'de `100`, `0x100` olmalı;<br>- 42 ve 45'te `100000` ondalık;<br>- 46'da `0xc029`, `0x8000` olmalı;<br>- 9, 32, 53, 63, 64'te varsayılan eksik;<br>- 29 ve 36'da BR'de olmayan resmi kural bayrağı.<br>"67 haritaya genişlet" işi silinir. | `CL/client.cpp:610-688`; `GameRoomButeMgr.cpp:1781-1846` | WP-LROOM | S |
| H8 | Veri anomalileri (X9) | — | Başsız (headless) süpürme: BR'nin açtığı her (mod, harita) çifti `ca_server_test` ile yüklenir. Yüklenmeyenler lobby'de gizlenir ve sapma olarak belgelenir. Bilinen eksikler:<br>- `DEATHROOM(TR)_VWRM.GMS`, `SQUARE_M_OFFICIAL.GMS`;<br>- `Tutorial.GMS` (kod `Training.GMS` kullanıyor);<br>- `LASTVEGAS_CCTF` dünyası;<br>- `OILRIG_(C)ESC` → `Level02GameControl`. | `SPAD/modes/gms_table.txt`, `gr.txt` | WP-MODES, WP-LROOM | S |
| H9 | Tick, konsol ve cfg farkı | — | B maçı:<br>- DServer `server.cfg` (RoundMax 30; `[GamePoint]`, `[TimeWeight]`, `[MiniMission]`, `[Event0-2]` …);<br>- TiDServer konsol değişkenleri;<br>- 20 Hz sabit adım (S12).<br>A maçı `Attributes\server.cfg` ve 33 ms ile kalır. | `ServerConfigButeMgr.cpp:56-110`; `TiDServer.cpp:876-939`; `servermgr.cpp:1216-1257` | WP-LOCALHOST, WP-SHELL | M |
| H10 | Odak ve zaman | Pencere odakta değilken oyun zamanı donuyor | Varsayılan 1:1 kalır. Bot ve test oturumları için `alwaysfocused 1` geliştirici ayarı. Kontrolör API'si dt=0 tick'lere dayanıklı olmalı. | `clientshell.cpp:440-447`; `servermgr.cpp:1259-1275` | WP-BOTCTL, WP-SPTEST | S |
| H11 | Test kancası (sptest) | YOK | Yalnız `CA_AUTOTEST=1` ile kayıt olur. `end_match(win/lose)`, `kill_team(team)`, `set_time_left(s)`, `dump_state()`. Final davranışına etkisi yok. | — | WP-SHELL | S |
| H12 | Bot kontrol kancası (X8) | — | Bölüm 3. | — | WP-BOTCTL (T5) | M |

### 2.3 AI ve botlar

| Özellik | Bugün | Hedef / iş | Referans | WP |
|---|---|---|---|---|
| AI çekirdeği native | Derleniyor; Cabin Fever'da AI doğrulanacak | `ca_server_test`: CABINFEVER'da 30 s içinde en az 1 `CAIHuman`. Kalan sadakat işleri:<br>- B25: `clock()` macOS'ta CPU zamanı ölçüyor, duvar saatine çevrilmeli;<br>- K7 (FP);<br>- `GetTickCount` zamanlayıcıları milisaniye duvar saati;<br>- `AI.cpp.patch` (`UpdateRunaway` set_intersection) bilinçli sapma olarak belgelenir. | `AI.cpp:4027-4275`; `AIGoalMgr.cpp:837-1073`; `AIStimulusMgr.cpp:1187-1300` | WP-MODESA (doğrulama), WP-BOTS (AI yamaları) |
| AI izleme modu | YOK | Her AI için saniyede bir hedef/durum satırı (`CA_AI_TRACE=1`), Wine ile karşılaştırmak için. | — | WP-BOTS |
| SCOP/COOP görev düşmanları | Cabin Fever'da | Tur ve zorluk başına spawn tabloları, AIBUTES_SCP şablonları, IFS ve CF2 boss ile NPC yetenekleri (`AI.cpp:9311-11373`). | `CooperativeMissionMgr.cpp:2823-2975` | WP-MODESA |
| BDM oyuncu benzeri botlar | Kod hazır | 1:1 bring-up (2.1). Veri:<br>- BOTINFO: 36 BotInfo, 79 profil (Normal 22, Hard 25, Extreme 26, Tutorial 6), 36 ItemInfo, 3 sohbet seti;<br>- AIBUTES_SINGLE: 12 beyin, 40 şablon;<br>- AIGOALS_SINGLE: `BDM_Bot`, `Bot_Guard`. | `BotDeathMatchMissionMgr.cpp:575-648` | WP-MODESA |
| Müttefik bot (BDM tarzı) | YOK (liste tek seferlik ve yalnız düşman) | İkinci liste oyuncunun takımına; patrol düğümleri zaten Alpha ve Bravo için var. Uzantı. | `BotInfoMgr.cpp:47-77` | WP-CLIENTBOT, WP-BOTS |
| Bot AI dosya seçimi | Yalnız GMS `[FileOverride]` | Botlu (harita, mod) çiftlerinde `aibutes_Single` / `aigoals_Single` yükleyici kuralıyla. Coop NPC'leri ile botlar aynı maçtaysa birleşik dosya gerekir (override münhasır). | `CBAGameServerShell.cpp:846-877`; `AIButeMgr.cpp:114-127` | WP-BOTS |
| FFA düşmanlığı | — | Yeni kural yok. İnsanlar zaten `roomUserKey+1` alıyor (`GameServerShell.cpp:1712-1718`). Botlara 100+n verilir; `MAX_TEAM=3` dizileri ve patrol sahipliği taşmamalı. | `BotDeathMatchMissionMgr.h:19` | WP-BOTS |
| Hedefli modlarda bot | YOK | Nesneler botu kabul eder; `CPlayerObj*` yerine HOBJECT + BotID saklanır. Yeni hedef sınıfları: GotoObjective, CarryFlag, PlantBomb, DefuseBomb, CaptureZone, EscortVIP. Nexon referansı yok, 1:1 değil. | `BombZoneTrigger.cpp:564-915`; `DropBombItem.cpp:289`; `EscapeZoneTrigger.cpp:109/243/295`; `GameServerShell.cpp:2500-2506` | WP-MODES |
| Squad AI birimleri (SQM) | Kod var | Yerel barındırma ile birlikte çalışır. Bot kontrolüne örnek olur (follow, attack-move, hold). | `SquadUnitMgr.cpp`; `SquadMatch2MissionMgr.cpp:470-580` | WP-MODES |

### 2.4 Lobby özellikleri

"Bugün" sütunu cae-lobby'nin durumudur. Hedef her zaman "orijinal sunucunun tek kullanıcıya verdiği cevap"tır.

| # | Özellik | Bugün | Hedef (tek oyunculu) | Referans | WP | Boyut |
|---|---|---|---|---|---|---|
| L1 | Auth el sıkışma ve giriş | Yalnız "admin"; her girişte 3/30 (yeni karakter); `ECHO_SERVER`/`USERALIVE`/`ERROR_MSG`/`SERVER_STATE` cevapsız | Kalıcı hesap. NAuth dallanması: karakter yoksa 3/30, varsa başarılı `CAR_NAuth`, ardından `AC_ServerGroup` ve `AC_ServerList`. Bütün istekler cevaplanır. Normal hesap tipi. | `SV/AuthServer/source/UserProcess.cpp` (UTF-16) `HCA_NAuth` 356, `SendServerList` 928; `cbp_checkauthentication` | WP-LCORE | M |
| L2 | Karakter oluşturma ve takma ad | Kural yok; bellekte | UTF-16 4-12 karakter, yasaklı kelime filtresi, benzersizlik. `cbp_character_create` etkileri, `cbp_inventory_add_and_equip_default_items_for_new_user` (BR metni projeden farklı), `renewal_starter_package`. `CL_CHAR_NAME_CHECK`. | `HCA_CharCreate` 448, `HCA_CharNameDuple` 531 | WP-LCORE | M |
| L3 | Lobby girişi ve push dizisi | Yalnız `CLR_CharLogin` (sürüm 0) | `R_CharLogin` sırası (`DBProcess.cpp:5764-5884`): son kullanma listesi, açık sistemlerin init'leri, `LC_OFCR_ItemList`, etiketler. Sürümler `CBT_TableVersion`'dan (22 satır). Çıkışta ekipman ve GameOption kaydı. | `UserProcess_CL.cpp:39-155` | WP-LCORE | L |
| L4 | Karakter bilgisi, kayıtlar, derece | Sabit alanlar, `total_rank=65` | `CHARACTER_INFO` alanlarının hepsi kalıcı. Derece EXP'den (`CBT_GradeInfo`, 61 satır). `CL_QUERY_USER_INFO` ve `CL_CHANNEL_USER_INFO`. | `cbp_character_info` (613 satır) | WP-LCORE | M |
| L5 | B maç sonucu ödülleri | YOK | Launch kanalı: `HDL_UserGameResult` / `Coop` / `Quarantine`, `SetCharacterUpdate_*`, `cbp_character_Info_update` (fireteam SP'leri dahil), derece atlama, HiSec alımı, eşya kullanımı, görev ilerlemesi. Politika S10. | `LaunchProcess.cpp:232-370`, `1083`, `1119-1220`, `2247-2284` | WP-LPROG | XL |
| L6 | Tek oyunculu oda, rank, ödül, bilet, günlük sınır | Start/end öykünüyor; rank 0, ödül -1, `used_ticket` 0, kalan 0; `LC_SINGLEPLAY_INFO` yok; `CL_GAMEROOM_RETURN` oyunu bitiriyor (RoomReturn, `in_play` temizlenir) | `CalcSinglePlayRank` bit bit (32-bit float). `CBT_SingPlayRankData`: 7 BDM + 6 SCOP satırı; `RankPoint` D..S. `cbp_Character_SinglePlay_Result` → `CBT_SingPlayReward` (80 satır):<br>- GP ürünleri 14955-14964 (90-200 GP);<br>- EXP ürünleri 14965-14974 (140-300 EXP);<br>- ödül kasaları 13498-13500.<br>Günlük 5 (`SH/TypeDefine.h:240`). Biletler 9091/9092/9093 (FunctionInfo 300/200/100). Erken çıkış sayacı düşürür ve bileti tüketir. `LC_SinglePlayInfo`, `LC_ChannelLeave` / `Enter`. `CL_GAMEROOM_RETURN` `in_play`'i temizler. | `UserProcess.cpp:9403-9717`, `6567-6580`, `9782`; `SinglePlayRankManager.cpp:96-214`; `DBProcess.cpp:10118-10320` | WP-LPROG | M |
| L7 | Tutorial tamamlama | YOK (`0x30016` atlanıyor) | `CLR_TutorialComplete`, ilk sefer ödülü, tekrar bayrağı. | `UserProcess_CL.cpp:2607`; `UserProcess.cpp:7592`; `cbp_complete_user_tutorial` | WP-LPROG | S |
| L8 | Envanter, kuşanma, yüklemeler | 6 sabit eşya, durumsuz onaylar | `InventorySeqNo` kimlikleri, sayaçlar, süre bitimi. Normal ve OFCR sayfaları, `EQUIP_TYPE` kuralları, ataşmanlar, function/skill/free-pass yuvaları, auto-equip. | `UserProcess_CL.cpp:444-676`, `1207-1253`; `CharacterInventoryManager.cpp` | WP-LINV | L |
| L9 | Eşya yaşam döngüsü | Hiç bitmiyor | Açılışta ve maçtan sonra son kullanma taraması. Geri satış (`CBT_ItemInfo_SellBackPrice`, 1,624 satır; kiralık eşyada `ERD_RENT_SELLBACK_NOT_ALLOWED`). Yenileme kiti çekilişi. Inbox satışı. Dayanıklılık ve tamir yok. | `HCL_CharItemPeriodFinsh` 1262; `HCL_CharItemExpire` 838; `HCL_ExtendItem` 768 | WP-LINV | M |
| L10 | GP mağazası ve katalog listeleri | CAE verisi; aynı ürünü ikinci kez alamıyor; ShopView boş | BR katalog (`CBT_ProductInfo` 24,449). Listeler `CBT_TableVersion` ile: ShopView 4,201, Gift 137, Hot 6, New 6, Price 1, ShopEvent 47, FirstBuy 8. `ActivateItem` anlamı (ConsumeType 0/3/4/5/7/11), kiralama, sahip olunan eşyayı uzatma, sepet, renk seçeneği, rütbe kilidi. | `UserProcess.cpp:1530-1720`; `UserProcess_ProductActivation.cpp` | WP-LSHOP | L |
| L11 | NX cüzdanı, inbox, etkinleştirme | 1e9; inbox ürün kimliğine göre anahtarlı | Cüzdan kalıcı (başlangıç S13 ve karar 0.3/2). Sayfalı inbox: uproduct kimliği, gönderen, mesaj, bitiş tarihi. 6 etkinleştirme türü: `_to_gp_only`, `_to_exp`, `_to_item`, `_to_items`, `_to_product`, `_to_products`. Sistem ödülleri inbox'a eklenir. | `DBProcess_ProductActivation.cpp`; `R_UserStore` 6083 | WP-LINV | L |
| L12 | Supply case, gacha, yenileme, Myst, Roulette, HiSec | Düzgün dağılımlı rastgele; Myst ve LuckyBag kasaları boş | `_GachaPop` / `_RenewalPop`: `CBT_ShuffledIndex` (30,000) ve kalıcı tur. Tablolar: `GachaponInfo_Item` 7,032, `_Product` 20,264, Double 13/101, `RenewalKitInfo` 154. Myst Choice, Roulette, HiSec kasaları. | BroadcastServer `LobbyProcess.cpp:270-390`; `DBManagedData.cpp:285` | WP-LSHOP | L |
| L13 | Kuponlar | Cevapsız | BR `HCL_UseCoupon`'u faturalamaya iletiyordu. Yerelde `ERR_NEXON_CS/66` ile fail yanıtı. | `UserProcess_CL.cpp:1298-1338`; `Profile.cpp:200` | WP-LSHOP | S |
| L14 | Gunsmith forge, customize, remodel | YOK | Önce BR arayüzünün bunları gösterip göstermediğini doğrula (BR düzeninde `btn_Synthesis` ve `btn_convert` gizli). Gösteriyorsa port edilir. | `UserProcess.cpp:8892-9062`; `cbp_user_forge_item` | WP-LSHOP | L |
| L15 | Function eşya kullanımı | Yalnız süre döner | Her alt tip ayrı: takma ad, yüz, renk, arka plan, KDR sıfırlama, EM/SEM, silah seti, nişangah, varsayılan silah, sahte işaretler, marble zarı, megafon (kendine yankı). | `UserProcess.cpp:2110-2608`, `9353-9396`, `9814` | WP-LINV | L |
| L16 | Derece atlama ödülleri | YOK | `CheckCharacterGradeUp` → `cbp_character_receive_rewards` (`ProductID0..4`, 157 referans) → `LC_CharUpdateGrade` ve inbox mesajı. | `DBProcess.cpp:1083`, `3228` | WP-LPROG | M |
| L17 | Başarımlar ve madalyalar | YOK | `COMBATARMS_LOG.bak`: 94 base, 198 condition, 60 unlock, 0 ödül. Koşullar B sonuçlarından değerlendirilir. Tek oyunculu mod ilerletmez (1:1). | `UserAchieveManager.cpp`; `LaunchProcess.cpp:2247` | WP-LLIVE | L |
| L18 | Görevler, bingo, seed, hottime | YOK | Silah görevleri (108) ve koleksiyon görevleri (120) tarihten bağımsız ve açık. Günlük görev, bingo, hottime, seed ve yoklama takvime bağlı (S15: kapalı). Oyun içi görev seti sunucuya `DAILYQUESTINFO` ile gider. | `UserProcess.cpp:8757-8892`; `DBProcess_04/07/08/10.cpp` | WP-LLIVE | XL |
| L19 | Mod/harita listesi, odalar, hızlı katılma | `CL_MODE` doğru bitli; oda listesi yok; multi oda 144 ile reddediliyor | H7 düzeltmesi. `CL_ROOM_LIST` sayı 0 (ya da kendi tek oyunculu odası). Multi oda orijinal hata yanıtıyla reddedilir (S18). Quick join "uygun oda yok" sonucu verir. B modları tek oyunculu başlatmada `_SetDataNormal` aralıklarıyla doğrulanır. | `ModeManager.cpp`; `UserProcess.cpp:3502-6562` | WP-LROOM, WP-LPROG | M |
| L20 | Kanal, sohbet, seçenekler, dil, kelime filtresi, saat | Kanal ve sohbet yankısı; diğerleri yok | `CLR_CharOption` (32 bit, kalıcı), private enter/leave, dil seçimi, `CBT_WordFilter` ve sürümü, `CL_SERVER_TIME_SYNC`, `CL_CHAR_STATUS`. | `UserProcess_CL.cpp:246-341`, `3096-3215`, `3373` | WP-LROOM | M |
| L21 | Sosyal ve yalnız çok oyunculu özellikler | Cevapsız | Kimse çevrimiçi değilken orijinalin cevabı:<br>- fısıltı: "kullanıcı yok"; engelleme listesi kalıcı;<br>- klan yok (`m_dwClanUID=0`); Clan HQ fail;<br>- MGM ilişkisiz;<br>- hediye: "alıcı yok";<br>- davetler fail; rapor ve GM komutları ack;<br>- sıralama tek kayıt ya da "sezon yok";<br>- ladder açık saat yok;<br>- AD yalnız saklanır;<br>- messenger istemcinin offline stub'ında (K2). | `UserProcess_CL.cpp:1883-2500`, `2908-2992`, `3233-3372`, `3644-3680`, `4132-4200` | WP-LLIVE | M |
| L22 | Etkinlikler ve geçişler | YOK | S15: "etkinlik yok" yanıtları (sürüm 0, boş bilgi). Eşya tabanlı MonthlyPass ve FreePass Gold envanterde çalışır. | `DBProcess.cpp:7587-9999` | WP-LLIVE | M |
| L23 | Kalıcılık ve statik veri | YOK | S2, S3. | — | WP-SPDATA, WP-LCORE | L |
| L24 | Her isteğe fail yanıtı | Sessiz düşürme | `protocol_check` verisinden üretilen CL→CLR tablosu. Uygulanmamış her istek için `SendFailResponse` (tam yapı boyutu, `ERR << 16 | ERD`). BR'de bilerek cevapsız kalan kimlikler listelenir. | `NetworkManager.cpp:580-598` | WP-LCORE | M |
| L25 | Yerel Launch kanalı | YOK | S9. Yön lobby→host: `LD_GameStart`, `LD_PrepareEnter` (+ CRC). Yön host→lobby: `DL_UserGameResult` / `Coop` / `Quarantine`, oyun sonu, HiSec, eşya, görev. | `Protocol_Launch.h`; `LaunchSvrModule.cpp:362-363`, `1434-1488` | WP-LCORE, WP-LPROG, WP-LOCALHOST | M |
| L26 | Zaman politikası | Örtük yerel saat | S14; son sıfırlama zaman damgaları saklanır; `--now`. | `UserContext.cpp:1174-1186` | WP-LCORE | S |

### 2.5 Ekranlar, popup'lar, HUD

Envanterin tamamı ekran okuyucu haritasındadır: 17 ekran, 59 popup, 46 HUD bileşeni, 23 mod HUD'u. Buradaki tablo yalnız ekran gruplarının lobby'ye bağımlılığını ve kabul testlerini verir. Her ekranın E2E betiği, özelliği teslim eden WP'nin dizinindedir (4.3).

| Ekran / grup | Lobby'ye bağımlılık | Durum | Kabul testi |
|---|---|---|---|
| LOGIN 7, MAIN 1 | L1 | ÇALIŞIYOR (giriş) | `core/login_ok`, `core/login_badpw` (`--strict-password` → `wait-popup MessageBox`), `core/lobby_down_90s` |
| NICKNAME 11 | L2 | KISMİ (giriş kutusu blocker'ı açık) | `core/char_create_rules`, `core/persist_restart` |
| SERVER_SELECT 8 + TutorialMode popup | L1, L3 | KISMİ | `core/server_channel` (`expect-log Channel Enter Ack OK`) |
| MAP_LIST 15 (oyun lobby'si) + DT widget | L19, L20 | KISMİ | `room/lobby_rooms`, `room/quickjoin_noroom` |
| WAITING_ROOM 14, single | L6 | KISMİ (SCOP Cabin Fever) | `sp/*` |
| WAITING_ROOM 14, multi | — | DIŞI (S18) | `room/multi_refused` |
| Yükleme ekranı | L20 (`CL_CHAR_STATUS`) | DOĞRULANACAK | Her maç testinde `wait-state GS_LOADINGLEVEL` → `GS_PLAYING` |
| RESULT 22 (+ LevelUp, AchieveBox, DailyQuest, Cinematic) | L5, L6, L16, L17 | KISMİ | `sp/*`, `prog/grade_up`, `sp/scop_53_*` (CF2 sineması) |
| INVENTORY 16 (+ inbox, kupon sekmesi, WeaponEquip, ModificationEquip, ColorSelect, Discard, SellItem, ExpiredItem, Perk) | L8, L9, L11, L15 | KISMİ | `inv/*` |
| GUNSMITH 17 / Shop (+ Buy/BuyMulti/Gift, SupplyBox1/2, Myst Choice) | L10, L12, L14 | KISMİ (boş katalog) | `shop/*` |
| CLAN 18 | L21 | DOĞRULANACAK (klansız durum) | `live/clan_none` |
| QUEST 19 (+ MGM sekmeleri) | L18, L21 | YOK | `live/quest_*` |
| GAME_OPTION 23 (modal) + Jukebox | L20 | DOĞRULANACAK | `room/options_persist`, `media/jukebox_list` (WP-MEDIA) |
| GAME_END 21 (modal çıkış) | L3 | DOĞRULANACAK | `core/exit_logout` |
| RANK 28 (modal) | L21 | YOK | `live/rank_open` |
| CHAT 25, MESSENGER 24 | L20, K2 | KISMİ | `room/chat_echo`, `live/messenger_empty` |
| Ladder / EMPTY 26, Quick Join popup'ları | L19, L21 | YOK | `live/ladder_hidden`, `room/quickjoin_noroom` |
| BACKGROUND üst çubuk, karakter kartı | L4 | KISMİ | `core/topbar_nav` (her düğme ekran değiştirir) |
| StartMenu ve etkinlik popup'ları (DailyAttendance, Bingo, Roulette, CombatMarble, Seed, Recommend, EventCalendar, Video) | L22 | YOK | `live/startmenu_sweep` (etkin girdiler açılır ve kapanır) |
| CharacterInfoBox, UserTooltip, Report, Coupon, Help | L4, L13, L21 | KISMİ | `live/charinfo_tabs`, `shop/coupon_invalid` |
| Oyun içi HUD çekirdeği (crosshair, sağlık, silah, radar, kill log, scoreboard, harita, radyo, sohbet, oy) | — | DOĞRULANACAK | `sp/*` ekran görüntüleri; WP-REF referansları |
| Mod HUD'ları (23 sınıf) | — | A için DOĞRULANACAK; B için YOK | `modes/<KEY>_<map>` |
| Derlenmeyen / ölü UI (LAN ekranları, Cosmetic, Modification, MissionLog …) | — | DIŞI | — |

Her lobby ekranı ve popup'ı için bir **"takılmazlık" süpürmesi** (`live/nohang_sweep`, WP-SPTEST) çalışır. Kabul: her ekran ve popup 10 s içinde açılır ve kapanır; hiçbiri cevapsız bir isteği bekleyip asılı kalmaz.

### 2.6 Veri kaynakları

| Kaynak | Kullanım | Not |
|---|---|---|
| `DB/COMBATARMS.bak` (= `Services/DB/COMBATARMS.bak`) | **Ana kaynak**: 163 dolu tablo, 319 prosedür | BR (`CBT_LocalInfo`: `codeGame` 67117575), Ekim 2023. Git'te değil. |
| `DB/COMBATARMS_LOG.bak` | Başarım tabloları, LOG prosedürleri | Git'te değil. |
| `MacPort/Client/Game/ATTRIBUTES.rez` (Aralık 2024) | İstemci kataloğu; tutarlılık kahini | `rez.py extract --bute` + cafish |
| `DS/*.cfg`, `DS/*.ini` | Yalnız `ObjectDS` (S7) | KR kopyaları (`Servers/BIN/CAKR Live Config`) daha eski, kullanılmaz. |
| `DS/Game/Object.lto` | B kuralları için kahin (Wine) | Pahalı, isteğe bağlı. |
| `SV/LobbyServer`, `SV/AuthServer`, `SV/LaunchServer`, `G/DServer/TiDServer.cpp` | Davranış referansı | Port kaynağı. |
| **Kullanılmayacaklar** | `DB2/*` (eksik katalog, 24,449 ürünün yalnız 11,386'sı), `VISMS.bak` / `SQLQuery31.sql` (gereksiz), `EU_Dev` / `RU_Dev` patch'leri (2012-13, BR değil), `Post-Deployment` tohumları, `ATTRIBUTES.rez.bak` (kurcalanmış Shopview), CAE `ITEMS` / `SHOP_ITEM_LIST*.compressed` (başka sürüm; 20,391 ortak ürün kimliğinden yalnız 4'ü aynı eşyaya denk geliyor) | |
| **Hiçbir yerde olmayanlar** | `GamePlayCustomize.cfg`, `MMRCalculateParameter.cfg`; boş tablolar: `CBT__GradeReward`, `CBT_ExpRankReward`, `CBT_ProductInfo_SaleTag`, `_LimitedSale`, `CBT_AchieveReward` | Varsayılanlar belgelenir. |

### 2.7 Kapsam dışı

- Nexon messenger arkadaş listesi (offline stub, K2).
- Klan savaşı, ladder eşleştirmesi, gerçek faturalama.
- XIGNCODE ve anti-cheat.
- Web sayfaları (klan kurma, anket); WebBrowserCtrl stub'da kalır.
- Video yükleme ve kayıt (`bandicap`): PgDn işlem yapmaz.
- ESL, klan modları, CreditOffice.
- Çok oyunculu oda sekmesi (S18).

---

## 3. Bot kontrol kancası (tasarım; kod kullanıcıyla birlikte T5'te yazılacak)

### 3.1 İlkeler

1. **Kontrolör yoksa davranış 1:1.** Hiçbir orijinal goal set değişmez. `CAIGoalExternal` yalnız bir bot ilk komutu aldığında çalışma zamanında `ADDGOAL External` ile eklenir. Şablonu ATTRIBUTES.rez'e eklenmez, kodda doldurulur (şablon varsayılanları ilklenmemiş: `AIGoalButeMgr.cpp:41-44`).
2. **Kalıcı durum host'ta.** Object.dylib her maç yeniden yükleniyor (B28). Registry, plugin tanıtıcısı, soket ve kullanıcı durumu motor çalıştırılabilirinde yaşar.
3. **Object içinde yalnız ince adaptör.** Her world start'ta host'a sürümlü bir fonksiyon tablosu kaydeder, world end'de kaydı siler.
4. **Kararlı kimlikler.** Maç sınırını hiçbir HOBJECT veya `CAIObject*` geçmez.
5. **Tek iş parçacığı.** Komutlar yalnız sunucu tick'inde uygulanır. Böylece FP ve AI determinizmi korunur (B25, K7).
6. **Taşıma olarak `ServerAppMessageFn` kullanılmaz.** Her çağrıda `CPrint` yazıyor ve bilinmeyen kimlikte `ASSERT` veriyor (`CBAGameServerShell.cpp:2800-2815`). Bunun yerine doğrudan C fonksiyon tablosu kullanılır.
7. **Ağa açılmaz.** Yalnız dylib plugin ya da kullanıcının sahip olduğu Unix soket.

### 3.2 Katmanlar

```
kullanıcı kodu (Python/Lua betiği)       kullanıcı dylib'i
        │ satır-JSON, Unix soket                │ C ABI v1
        ▼                                       ▼
  yerleşik "socket" plugin  ───────►  BotControlRegistry (host, kalıcı)
                                        │ komut kuyruğu, doğrulama, hız sınırı
                                        │ trampolinler (plugin'in gördüğü API host'a ait)
                                        ▼
               ca_bot_server_table (maç başına; Object adaptörü kaydeder)
                                        │
                                        ▼
  L0: mevcut trigger sözlüğü   │  L2: CAIGoalExternal → AttackMove/Goto/Shoot ilkelleri
  (GOALSET, ADDGOAL, TARGET,   │  CBotRosterMgr: spawn, kaldırma, takım, respawn
   MOVE, FACEPOS, Crouch …)    │
```

### 3.3 Yaşam döngüsü ve çağrı noktaları

Object tarafında çağrılar tek satırdır ve weak fonksiyonlara gider. Hepsini WP-SHELL ekler (WP-BOTS'un `game/botctl/` dosyalarına bağlanırlar).

| Olay | Yer | Not |
|---|---|---|
| `botctl_ServerInit()` | `CCBAGameServerShell::OnServerInitialized` sonu (`CBAGameServerShell.cpp:515`) | Host bağlantısını yoklar. |
| `botctl_WorldEnd()` | `CGameServerShell::PreStartWorld` başı (`GameServerShell.cpp:764`) | Tabloyu siler: `ltmac_BotUnregister`. |
| `botctl_WorldStart(map, gameType)` | `PostStartWorld` başı (`800`), `m_pCharacterMgr->PostStartWorld` → `CAIPathMgr::Init` öncesi | Tabloyu kaydeder: `ltmac_BotRegister`. Sidecar nav enjeksiyonu (WP-NAV) de burada. |
| `botctl_Tick(dt)` | `CCBAGameServerShell::Update` içinde, `CGameServerShell::Update` hemen ardından (`CBAGameServerShell.cpp:676`) | Nesne güncellemelerinden önce çalışır; kuyruğa alınan komutlar aynı karede `CAIObject::Update` ile tüketilir. `GetAIFreeze` sırasında komutlar ertelenir. |
| `botctl_Event(ev)` | **Çağıran tarafta**: `Destructible.cpp:2347-2358` (bot öldürme yolu), `2950-2990` (`MID_AIHUMAN_FRAGGED` / `MID_PF_BY_BOT`), CAIHuman init, `CAIObject::HandleDamage` (`AI.cpp:2862`) | Türev mission manager'lar override ediyor ve tabanı çağırmıyor. Olayları çağıran tarafta yakalamak bu yöneticileri değiştirmeden bırakır. |

### 3.4 C ABI taslağı (`engine/sys/mac/botctl/ca_botctl.h`, sürüm 1)

```c
#define CA_BOTCTL_VERSION 1
typedef uint32_t ca_ent_id;          /* bot: BOTINFO profil indeksi (BotID); oyuncu/NPC: maç içi seri */
typedef struct { float x, y, z; } ca_vec3;

typedef struct {
  ca_ent_id id; uint8_t kind;        /* 0 oyuncu, 1 bot, 2 NPC */
  uint8_t team, alive, _pad;
  ca_vec3 pos, vel; float yaw, pitch;
  int32_t hp, armor, weapon_id, weapon_slot, clip, ammo;
  const char *state, *goal;          /* yalnız geri çağrı süresince geçerli */
  ca_ent_id target; float awareness;
} ca_entity;

typedef struct {
  uint64_t tick; double game_time; const char *map; int32_t game_type, mission_state;
  int32_t score[3]; uint32_t count; const ca_entity *ents;
} ca_snapshot;

typedef enum { CA_EV_WORLD_START, CA_EV_WORLD_END, CA_EV_SPAWNED, CA_EV_DIED,
               CA_EV_DAMAGED, CA_EV_TARGET, CA_EV_GOAL_CHANGED,
               CA_EV_ROUND_START, CA_EV_ROUND_END } ca_event_type;
typedef struct { ca_event_type type; ca_ent_id a, b; int32_t weapon, headshot, amount; } ca_event;

typedef struct {                     /* host'a ait trampolinler; maçlar arasında geçerli kalır */
  uint32_t version;
  int (*spawn)(int profile, int team);            /* BotID döner ya da <0 */
  int (*remove)(ca_ent_id);
  int (*move_to)(ca_ent_id, ca_vec3, int run);
  int (*move_to_node)(ca_ent_id, const char *node, int run);
  int (*aim_at)(ca_ent_id, ca_ent_id target);
  int (*face)(ca_ent_id, ca_vec3);
  int (*fire)(ca_ent_id, int mode);               /* 0 bırak, 1 tek, 2 burst, 3 basılı */
  int (*weapon)(ca_ent_id, int slot);
  int (*stance)(ca_ent_id, int crouch);
  int (*hold)(ca_ent_id, int on);
  int (*goalset)(ca_ent_id, const char *set);
  int (*freeze)(ca_ent_id, int on);
  int (*difficulty)(ca_ent_id, int bot_level);
  int (*release)(ca_ent_id);                      /* orijinal hedef seçimine dön */
  int (*raw)(ca_ent_id, const char *trigger);     /* L0 trigger dizgesi */
  int (*path_len)(ca_vec3 from, ca_vec3 to, float *out);
  int (*visible)(ca_ent_id eye, ca_ent_id target);
  void (*log)(const char *line);
} ca_bot_host_api;

typedef struct {
  void *user;
  void (*on_world_start)(void *user, const char *map, int game_type);
  void (*on_tick)(void *user, const ca_snapshot *s);
  void (*on_event)(void *user, const ca_event *e);
  void (*on_world_end)(void *user);
} ca_bot_plugin;

int ca_bot_plugin_init(const ca_bot_host_api *api, ca_bot_plugin *out);  /* plugin dylib'in tek girişi */
```

Object ile host arasındaki tablo (`game/botctl/ca_botctl_server.h`) ise şunlardan oluşur:
- `snapshot(ca_snapshot*)`,
- `apply(const ca_cmd*)`,
- `spawn(profile, team)`,
- `remove(id)`,
- `path_len`,
- `visible`.

Host fonksiyonları: `ltmac_BotRegister`, `ltmac_BotUnregister`, `ltmac_BotTick`, `ltmac_BotEvent`. Plugin hiçbir Object sembolüne bağlanmaz.

### 3.5 Komut sözlüğü ve eşlemeleri

| Komut | Eşlendiği orijinal ilkel | Referans |
|---|---|---|
| `move_to` / `move_to_node` | `kState_HumanAttackMove` `SetAttackMoveDest` veya `CAIHumanStrategyFollowPath::Set`; hedef AIVolume dışındaysa reddedilir | `AIHumanStrategy.cpp:1644`, `1716`; `AIMovement.cpp:1225` |
| `aim_at` / `face` | `CAIObject::Target`, `FacePos`, `SetLookPitch` / `SetLookTwistYaw` | `AI.cpp:6895`, `5966`, `10614`, `10626` |
| `fire` | `CAIHumanStrategyShoot::ForceFire` / `Aim` / `Fire` | `AIHumanStrategy.cpp:4542`, `4845`, `4858` |
| `weapon` | `SetCurrentWeapon` / `ChangeWeapon` | `AI.cpp:10118`, `10441` |
| `stance` | `SetPosture`; Crouch/Stand trigger | `AI.cpp:4334`; `AIHuman.cpp:108-113` |
| `goalset` / `raw` | `AIGoalMgr::HandleCommand` (`GOALSET`, `ADDGOAL`, `REMOVEGOAL`, `goal_<Goal> k=v`); `SendMixedTriggerMsgToObject` | `AIGoalMgr.cpp:1355`; `AI.cpp:2476-2564`; `BotDeathMatchMissionMgr.cpp:510-526` |
| `freeze` | `SetAIFreeze` | `BotDeathMatchMissionMgr.cpp:190-204` |
| `difficulty` | `SetBrain` / `SetAITemplate` / `SetAccuracyModifier` + BotLevel profilleri | `AI.cpp:7598`, `7714`, `7234` |
| `spawn` / `remove` | `CBotRosterMgr` (BDM `CreateAI` spawn dizgesi, `FindStartPoint`) | `BotDeathMatchMissionMgr.cpp:575-697` |
| `hold` / follow (ileride) | SquadUnit örneği: `SetHighestBaseImportance`, Follow durumu | `SquadUnitMgr.cpp`; `AIHumanState.cpp:6952-7230` |
| `release` | `RestoreBaseImportance`; External önemi 0'a iner | `AIGoalAbstract.h:146-147` |

`CAIGoalExternal`, `AIGoalTypeEnums.h:102`'de `DodgeGrenade` sonrasına `_SinglePlay` içinde eklenir. Komut yokken `RecalcImportance` 0 döner ve orijinal hedef seçimi (Patrol, Attack, Chase, Cover, DodgeGrenade) olduğu gibi çalışır. İsteğe bağlı "kukla" modu `LockGoal` ile hedef çürümesini kilitler (`AIGoalMgr.cpp:804`).

### 3.6 Gözlem ve olaylar

- **Snapshot.** Her tick ya da istendiğinde. Kaynaklar:
  - `CAIObject::GetAIList` (`Ai.h:582`), `CPlayerObj::GetPlayerObjList` (`PlayerObj.h:334`);
  - `GetBotID`/`IsBotMode` (`Ai.h:662-663`), `GetTeam`, `GetCurrentWeapon`;
  - `GetState()->GetName` (`AIState.h:155`), `GetGoalMgr()->GetCurrentGoal` (`AIGoalMgr.h:114`), `GetTarget`;
  - mission state (`g_pServerMissionMgr`).
- **Sınırlı sorgular.** `IsObjectVisibleFromEye` (`AI.cpp:5480`), `CAIPathMgr::FindPath` (`AIPathMgr.h:96-99`), `g_pAIVolumeMgr->FindContainingVolume`.
- **Olaylar.** Spawned, died (öldüren, silah, headshot), damaged, target_acquired, goal_changed, round_start/end, world_start/end.

### 3.7 Kimlik, roster ve istemci senkronu

- **BotID = BOTINFO profil indeksi**, istemcide (`BOT_INFO.nID`) ve sunucuda (`stAIInfo.nID`) aynı sayı. Kontrolör kimlik icat etmez.
- **Seviye havuzu.** Normal 22, Hard 25, Extreme 26, Tutorial 6 profil. Kullanılmış profil yeniden verilmez (`ResetUsedInfo`). Havuz bitince `spawn` hata döner.
- **Yeni sunucu→istemci alt tipleri.** Kontrolörün yarattığı botlar için `MID_BOT_ADDED` / `MID_BOT_REMOVED` (`MID_BOT_INFO` 244; mevcut alt tipler 0-3, yeniler 16-17; `SH/MsgIDs.h:789-806`). İstemci profili BOTINFO.TXT'den çözer ve `AddBot` / `RemoveBot` çağırır. Bu yoksa bot isim etiketi ve skor tablosu satırı olmadan dolaşır.
- **BDM'nin 1:1 yolu** (istemcinin başlattığı `MID_BOT_CREATE_LIST`) korunur.

### 3.8 Taşıma

- **Dylib plugin.** `CA_BOT_PLUGIN=/yol/plugin.dylib` ya da `Game/Bots/*.dylib`. Süreç başına bir kez açılır ve hiç kapatılmaz; plugin maçlar arasında durumunu korur.
- **Yerleşik "socket" plugin.**
  - Yer ve izin: `<AppSupport>/botctl.sock`, 0600.
  - Biçim: satır-JSON, bloklamayan; Tick'te yoklanır.
  - Snapshot aboneliği varsayılan 10 Hz'de hız sınırlıdır.

```
→ {"op":"hello","version":1,"subscribe":{"tick_hz":10,"events":true}}
← {"ev":"world_start","map":"OILRIG","game_type":28,"bots":[{"id":12,"team":2,"level":"Hard"}]}
← {"ev":"tick","t":4410,"ents":[{"id":12,"kind":"bot","team":2,"pos":[812,-40,1290],"hp":100,"goal":"Patrol","state":"Patrol"}]}
→ {"op":"move","bot":12,"node":"PatrolNode_Bravo3","run":true}
→ {"op":"aim","bot":12,"target":0}
→ {"op":"release","bot":12}
← {"ev":"died","a":12,"b":0,"weapon":20,"headshot":1}
```

- **İsteğe bağlı istemci konsolu.** `bot list|add|remove|goalset|follow` komutu `_FINAL`'den bağımsız kaydedilir; yeni `MID_BOT_INFO` dev alt tipi BotControlHost'a gider.
- **Hata ayıklama çizimi.** Çizgi ve etiketler için yalnız dev bayrağıyla açık bir API.
- **Autotest.** `bot <json>` komutu aynı API'yi kullanır.

### 3.9 Zamanlama, odak, determinizm

- Pencere odakta değilken oyun zamanı durur ve Tick `dt=0` alır. Kontrolör buna dayanıklı olmalı ve duvar saatine göre eylem kuyruklamamalıdır. Bot-bot oturumları için geliştirici ayarı `alwaysfocused 1` (mevcut konsol değişkeni).
- Komutlar tick'in başında uygulanır; AI aynı karede günceller. Plugin geri çağrıları senkrondur ve süre bütçesi aşılırsa (2 ms) uyarı loglanır.
- `GetAIFreeze` (oyun sonu öncesi dondurma) sırasında komutlar ertelenir, snapshot `frozen=1` taşır.

### 3.10 1:1 garantisi (kabul ölçütleri)

- Plugin ya da soket yokken BDM ve SCOP E2E testleri bayt bayt aynı logu üretir (aynı tohumla `CA_AI_TRACE`).
- `External` hedefi hiçbir botun goal set'inde görünmez; ilk komuttan sonra yalnız o botta görünür.
- Kontrolör bağlanıp hiç komut vermezse AI izleri değişmez.

### 3.11 Birlikte kodlama için başlangıç

T5'te sırasıyla yazılacaklar:
1. Host registry ve dylib yükleyici;
2. Object adaptörü (snapshot, apply);
3. `CAIGoalExternal`;
4. soket plugin'i;
5. `tools/botctl/botctl.py` (küçük istemci kütüphanesi).

Kullanıcıyla birlikte yazılacak ilk denetleyici:

```python
import botctl
c = botctl.connect()                      # <AppSupport>/botctl.sock
@c.on("world_start")
def start(ev):
    for b in ev.bots:
        c.goalset(b.id, "BDM_Bot")        # orijinal davranış
@c.on("tick")
def tick(s):
    me = s.player()
    for b in s.bots(team=me.team):        # müttefik botlar
        if b.dist(me) > 600: c.move(b.id, me.pos, run=True)
        else: c.release(b.id)
c.run()
```

### 3.12 Bu tasarımın şimdiden gerektirdikleri (kodsuz rezervasyonlar)

- WP-SP0 yalnız başlık dosyalarını koyar, uygulama koymaz: `ca_botctl.h` (bölüm 3.4 metni) ve `ca_botctl_server.h`.
- WP-SHELL çağrı noktalarını weak, boş fonksiyonlara bağlar. WP-BOTS'un roster API'si kararlı BotID ve `apply` noktaları sunar.
- WP-BOTS `AIGoalTypeEnums.h`'e dokunmaz; enum ekleme T5'e kalır.
- WP-CLIENTBOT `MID_BOT_ADDED/REMOVED` için kodu yazar. Bu kod T2'de roster senkronu için de kullanılır.

---

## 4. İş paketleri

### 4.0 Kurallar

`PLAN_1TO1.md` §2.0'daki kurallar aynen geçerlidir: tek dosya sahipliği, yalnız kendi yaması için `mk/mkpatch.sh`, ayrı `BUILD=` dizini ya da worktree, APFS klonlu `CA_GAME_DIR`, `command grep -a -r`. Ek kurallar:

1. **cae-lobby dosya bazında bölünür.** WP-SP0, `CL/client.cpp`'yi davranış değiştirmeden `dispatch.cpp` ve `handlers/<alan>.cpp` dosyalarına ayırır. Bundan sonra her lobby WP'si yalnız kendi handler dosyalarını değiştirir. Dispatch tablosuna giriş eklemek tek satırlık bir sözleşmedir; WP-LCORE birleştirir.
2. **Her test kendi geçici durumunu kullanır.** E2E koşucusu her test için yeni bir `state.sqlite` ve lobby logu açar. Gerçek kullanıcı durumu asla kullanılmaz.
3. **A sınıfı regresyonu her birleştirmede.** `make e2e S=sp T=smoke` (Training, BDM map29 Normal, SCOP map18 Normal) yeşil olmadan B ile ilgili hiçbir şey birleştirilmez.
4. **1:1 dışı her değişiklik etiketlenir.** Kodda `// EXT:` yorumu, bu belgede "uzantı" notu.
5. **Disk.** Yaklaşık 45 GB boş. Birleşen worktree'ler silinir; `ObjectDS` derlemesi ayrı bir `BUILD` dizini ister.

### 4.1 Sahiplik devri

PLAN_1TO1'deki ilgili WP'ler kabul edildikten sonra koordinatör sahipliği şöyle devreder:

| Dosya / dizin | Önceki sahip | Yeni sahip | Koşul |
|---|---|---|---|
| `MacPort/cae-lobby/**` | WP-EMU | WP-SP0 (bölme), sonra dosya bazında WP-L* | WP-EMU işleri 1-3 kabul (tel boyutları, kimlik kaymaları, B29) |
| `engine/sys/mac/app/host_autotest.cpp`, `tests/autotest/**`, `tests/reference/**` | WP-HOST / WP-REF | WP-SPTEST (koşucu ve komutlar); suite dizinleri teslim eden WP'ye | M5 |
| `patches/ENGINE/runtime/client/src/clientshell.cpp.patch` | mevcut sahip (WP-HOST/WP-SERVER) | WP-LOCALHOST | M5 |
| `patches/GAME/ClientShellDLL/CombatArms/CBAConnectionMgr.cpp.patch` | WP-SERVER | WP-LOCALHOST | M4 |
| `patches/GAME/ObjectDLL/ObjectShared/{GameServerShell,ServerMissionMgr}.*.patch`, `patches/GAME/ObjectDLL/CombatArms/CBAGameServerShell.*.patch` | WP-SERVER | WP-SHELL | M4 |
| `patches/GAME/ObjectDLL/ObjectShared/{AI*,Destructible,Spawner}.*.patch`, `patches/GAME/ObjectDLL/CombatArms/{BotDeathMatchMissionMgr,BotTutorialMissionMgr,TDMGameControl}.*.patch` | WP-SERVER | WP-BOTS | M4 |
| `patches/GAME/ObjectDLL/CombatArms/{CooperativeMissionMgr,InfectedShipMissionMgr,Cabinfever2MissionMgr,TutorialMissionMgr}.*.patch` | WP-SERVER | WP-MODESA | M4 |
| Kalan `patches/GAME/ObjectDLL/CombatArms/*MissionMgr*.patch` ve hedef nesneleri (`FlagItems`, `FlagZoneTrigger`, `BombZoneTrigger`, `DropBombItem`, `EscapeZoneTrigger`) | WP-SERVER | WP-MODES | M4 |
| `patches/GAME/ClientShellDLL/{ClientShellShared/BotInfoMgr,ClientShellShared/CharacterFX,CombatArms/CBABotInfoMgr,CombatArms/CBAInterfaceMgr,CombatArms/HUDXMLScoreboard,CombatArms/HUDXMLDeadCam,CombatArms/HUDXMLForceMark,CombatArms/HUDXMLGameTypeMgr,CombatArms/CBAClientInfoMgr,CombatArms/ClientWeaponMgr,CombatArms/CBAMissionMgr,CombatArms/CBAPlayerMgr,CombatArms/ScreenXMLResult,CombatArms/XMLCreateRoomPopup,CombatArms/ScreenXMLWaitingRoom,ClientShellShared/XMLPerkPopup}.*.patch`, `patches/GAME/Shared/GameRoomButeMgr.cpp.patch` | WP-GAMEFIX | WP-CLIENTBOT | M5 |
| `patches/GAME/ClientShellDLL/ClientShellShared/TutorialModePopup.*.patch` | — | WP-MODESA | hemen |
| `package/**` | WP-DATA | WP-PKG | M5 |
| `mk/game.mk`, `mk/game_srcs.mk` | WP-FINAL | WP-FINAL kalır. Yeni `mk/object_ds.mk` WP-SHELL'in; `game.mk`'deki include ve yeni dizin satırlarını WP-SP0, WP-FINAL'ın onayıyla bir kez ekler. | — |
| `engine/sys/mac/dsys_interface.cpp` | WP-SERVER | WP-SERVER kalır; `ltmac_SelectServerModule` uygulamasını WP-LOCALHOST'un isteğiyle o ekler. | — |
| `engine/sys/mac/de_file.cpp`, `compat/hostpath.*` | WP-DATA / WP-CRT | Değişmez; `ltmac_SetServerCfgRoot` desteğini sahipleri ekler. | — |

### 4.2 WP'ler arası sözleşmeler

| Sözleşme | Sağlayan | Kullanan | Nerede |
|---|---|---|---|
| `ltmac_SelectServerModule(int cls)` | WP-SERVER (`dsys_interface.cpp`) | WP-LOCALHOST | `engine/sys/mac/ltmac_hooks.h` |
| `ltmac_SetServerCfgRoot(const char*)`; `..\X` çözümü | WP-DATA / WP-CRT | WP-LOCALHOST | aynı; `compat/hostpath.h` |
| `ltmac_SetServerAppHandler(IServerAppHandler*)` (gerekirse küçük motor yaması) | WP-SERVER | WP-LOCALHOST | aynı |
| `ltmac_LocalHostStartup(StartGameRequest*)` (sınıf tespiti, SP bayrağı) | WP-LOCALHOST | `clientshell.cpp` yaması (WP-LOCALHOST) | aynı |
| `ltmac_Bot{Register,Unregister,Tick,Event}` | WP-BOTCTL (T5); şimdilik weak boş | WP-SHELL çağrı noktaları, WP-BOTS adaptörü | `game/botctl/ca_botctl_server.h` |
| `ltmac_TestRegister(const ca_sptest_table*)` | WP-SPTEST (host) | WP-SHELL (`game/sptest/`) | `game/sptest/ca_sptest.h` |
| `CBotRosterMgr` API (spawn, kaldırma, takım, bot farkında sayım) | WP-BOTS | WP-MODES | `game/botctl/BotRosterMgr.h` |
| Launch kanalı yapıları | WP-LCORE (üretilir) | WP-LPROG, WP-LOCALHOST | `CL/launch_proto.hpp` ↔ `engine/sys/mac/localhost/launch_proto.h` (ikisi de `Protocol_Launch.h`'den üretilir, boyut assert'leriyle) |
| `product_grant()` / `product_activate()` | WP-LINV | WP-LSHOP, WP-LPROG | `CL/product_activation.hpp` |
| `progress_game_result()` (görev ve başarım ilerlemesi) | WP-LLIVE | WP-LPROG | `CL/live_progress.hpp` |
| Gizli (mod, harita) listesi | WP-MODES (süpürme) | WP-LROOM | `CL/data/master/hidden_pairs.json` |
| Master JSON şeması ve manifest | WP-SPDATA | WP-L* | `data/master/manifest.json` |

### 4.3 Ortak E2E altyapısı (WP-SPTEST'in sağladığı)

**Yeni autotest komutları** (`host_autotest.cpp`):

| Komut | Uygulama |
|---|---|
| `wait-popup <POPUP_ID>`, `wait-no-popup <id>` | `CXMLPopupMgr::IsVisible(const char*)` (`XMLPopupMgr.h:110`) |
| `wait-modal <screen>` | `CCBAScreenMgr::GetModalScreen()` + `GetScreenID()` |
| `wait-state GS_SCREEN / GS_LOADINGLEVEL / GS_PLAYING` | `CInterfaceMgr::GetGameState` (`InterfaceMgr.h:334`) |
| `click-ctrl <owner> <control>` | `CUIControl::GetChildControlByName`; tıklama noktası `GetBasePos() + size/2`, geri tampona ölçeklenmiş |
| `expect-lobby <regex> [ms]` | cae-lobby logunu kuyruktan izler |
| `test-endmatch win\|lose\|time`, `test-kill-team <t>` | sptest tablosu (yalnız `CA_AUTOTEST=1`) |
| `bot <json>` | T5 |

Ek olarak `XMLPopupMgr` görünürlük değişiminde `autotest: popup <id> shown/hidden` satırı loglanır.

**Koşucu.** `make e2e S=<suite> [T=<test>]` her test için şunları yapar:
1. `test_data.sh` ile APFS klonlu veri hazırlar;
2. cae-lobby'yi geçici durumla başlatır (`--state $TMP/state.sqlite --now <opsiyonel>`);
3. istemciyi `-autotest <suite>/<test>.txt` ile çalıştırır;
4. ardından `<test>.check` dosyasını çalıştırır.

`.check` dosyası, `cae-lobby --dump-state $TMP/state.sqlite` JSON çıktısı üzerinde `jq` ifadeleri ve lobby log grep'leri içerir. Çok çalıştırmalı senaryolar (yeniden başlatma, gün geçişi) `<test>.multi` ile tanımlanır.

**Koordinatlar.** `MacPort/tools/xmlcoords.py` XML.rez düzenlerini (1024x768 taban, ×1.25 ve ×800/768) 1280x800 geri tampon koordinatlarına çevirip `tests/autotest/coords.txt` üretir. Ama asıl yöntem `click-ctrl`'dir.

**Suite dizinleri:**

| Dizin | Sahibi |
|---|---|
| `tests/autotest/e2e/1to1/` (m1-m5, drop) | WP-SPTEST |
| `e2e/core/` | WP-LCORE |
| `e2e/sp/` | WP-MODESA (sonuç ve ödül `.check`'leri WP-LPROG'un) |
| `e2e/prog/` | WP-LPROG |
| `e2e/inv/` | WP-LINV |
| `e2e/shop/` | WP-LSHOP |
| `e2e/room/` | WP-LROOM |
| `e2e/live/` | WP-LLIVE |
| `e2e/modes/` | WP-MODES |
| `e2e/nav/` | WP-NAV |
| `e2e/pkg/` | WP-PKG |
| `e2e/botctl/` | WP-BOTCTL |

### 4.4 Paketler

#### WP-SP0: Koordinasyon ve iskelet (seri, ilk iş)

**Sahiplik (geçici):**
- `engine/sys/mac/ltmac_hooks.h` ve `ltmac_hooks_default.cpp` (yalnız yeni bildirimler ve weak varsayılanlar);
- yeni boş dizinler: `engine/sys/mac/localhost/`, `engine/sys/mac/botctl/`, `game/botctl/`, `game/sptest/`, `game/nav/`, `game/botgoals/`;
- `mk/game.mk`'ye tek seferlik satırlar (WP-FINAL onayıyla);
- `CL/client.cpp`'nin bölünmesi;
- `native/README.md`'nin sahiplik bölümü.

**İşler:**
1. 270-1 dalındaki `tests/autotest/e2e/` betiklerini ve `run.sh`'yi main'e al; `make e2e S=1to1` hedefini kur.
2. `CL/client.cpp`'yi davranış değiştirmeden böl: `dispatch.cpp` (kimlik → handler tablosu), `handlers/{auth,character,login,charinfo,inventory,equip,store,item_use,shop,box,mode,room,channel,chat,singleplay,misc}.cpp`.
3. Sözleşme başlıklarını yaz:
   - `ca_botctl.h` (bölüm 3.4), `ca_botctl_server.h`, `ca_sptest.h`;
   - `CL/launch_proto.hpp` ve `engine/sys/mac/localhost/launch_proto.h`: `SV/shared files/protocol/Protocol_Launch.h`'den üretilir; Win32 `offsetof` / `sizeof` assert'leriyle; `mk/wirelayout.py` yolu.
4. Hook bildirimleri (4.2) ve weak boş uygulamaları.
5. 4.1 devir tablosunu README'ye işle.

**Kabul:**
- `make && make game && make test` yeşil.
- `make -C ../MacPort/cae-lobby test` (`test_protocol.py`, `test_accept.py`, `test_native_decode.py`) yeşil.
- `make e2e S=1to1`, PLAN_1TO1'in o andaki durumundan kötü değil.

#### WP-SPDATA: Master veri çıkarma

**Sahiplik:** `MacPort/tools/bak2json/**`, `MacPort/cae-lobby/data/master/**`, `MacPort/cae-lobby/data/procs/**`.

**İşler:**
0. **Hemen:** `md/{mssql,bakdump,lob,parsebute}.py` prototipini repoya taşı. İki `.bak` dosyasının repo dışında yedeğini al.
1. Prototipi `bak2json.py` aracına yükselt: sayfa taraması, en yeni LSN, FixedVar, LOB kökleri, sistem katalogları.
2. `COMBATARMS_LOG.bak`: başarım tabloları ve LOG prosedürleri (sonuç ve başarım akışı).
3. Yerleşik denetimler (biri tutmazsa çıkış kodu sıfırdan farklı):
   - her tabloda çözülen satır sayısı = `rcrows`;
   - `CBT_ProductInfo` = istemci `SHOP_ITEM_LIST` + `RENTAL` (bilinen 4 aksan farkı listelenir);
   - `CBT_ItemInfo` ⊇ istemci ItemInfo;
   - ödül tablolarında kırık ProductID / ItemNo yok;
   - `CBT_GradeInfo` = `LEVELS.TXT`.
4. Çıktı: tablo başına JSON, `procs/*.sql`, `manifest.json` (iki `.bak` dosyasının SHA-256'sı, satır sayıları). Belirlenimci: iki çalıştırma bayt bayt aynı çıktı verir.
5. Kullanılmayacak kaynakları (2.6) `MacPort/tools/bak2json/README.md`'ye yaz.

**Kabul:**
- `bak2json.py --check` 0 uyuşmazlık.
- 163 dolu tablo ve 319'dan az olmayan COMBATARMS prosedürü; LOG tabloları da dahil.
- İki çalıştırmanın SHA'ları aynı.

#### WP-SPTEST: Autotest ve E2E altyapısı

**Sahiplik:** `engine/sys/mac/app/host_autotest.cpp` (devir), `tests/autotest/{run_e2e.sh,coords.txt,1to1/**}`, `tests/reference/**` (devir), `MacPort/tools/xmlcoords.py`, `tests/autotest/e2e/live/nohang_sweep*` (WP-LLIVE ile ortak `.check`).

**İşler:** 4.3'teki komutlar ve koşucu; `--dump-state` sözleşmesi (WP-LCORE ile); takılmazlık süpürmesi; Wine referans görüntülerinin üretim komutları.

**Kabul:**
- Her yeni komutun kendi küçük test betiği var (`tests/autotest/host/cmd_*.txt`).
- m1-m5 yeni komutlarla yeniden yazıldı ve geçiyor.
- Süpürme çalışıyor ve başarısızlıkları listeliyor (yeşil olması T3'e kadar beklenmez).

#### WP-LCORE: Lobby çekirdeği

**Sahiplik:**
- `CL/{app,server,connection,socket,main,config,log,clock}.*`, `CL/dispatch.*`;
- `CL/store/**` (SQLite şeması, göçler), `CL/master/**` (genel JSON yükleyici, manifest ve REZ denetimi);
- `CL/handlers/{auth,character,login,charinfo,misc}.cpp`, `CL/fail_response.*`;
- `CL/launch_server.*` (10003 dinleyicisi ve yönlendirme);
- `CL/launch_proto.hpp`, `tests/test_core*.py`, `tests/test_fail_responses.py`, `tests/autotest/e2e/core/`.

**İşler:**
1. Şema: `CBT_User`, `UserDetailInfo`, `UserGameModeInfo`, `UserInventory`, `UserEquipItems`, `UserStore`, `UserSinglePlayInfo`, `UserAchieve`, görev, bingo ve seed tabloları, `GachaTurn`, `UserEx`, `UserInventorySlot`. Şema sürümü ve göç yolu. Handler başına transaction.
2. L1, L2, L3, L4 (bölüm 2.4). GM hesap tipi kaldırılır. CAE'nin tanrı modu sabitleri yalnız `--sandbox-wallet` ile kalır.
3. L24: CL→CLR yanıt tablosu `protocol_check` verisinden üretilir. Bilinmeyen her istek `SendFailResponse` ile cevaplanır. BR'de kasıtlı cevapsız kimlikler ayrı bir listede.
4. `lobby.ini` (S10, S13, S14), `--now`, `--dump-state`, `--state`, `--launch-port`.
5. Launch dinleyicisi: bağlanan host'a `LD_*` gönderir, gelen `DL_*` mesajını handler tablosuna yönlendirir.

**Kabul:**
- Python testleri: iki ayrı girişte aynı karakter, takma ad ekranı yok. `R_CharLogin` push sırası referans listesiyle aynı. Her CL kimliği Release_BR boyutunda bir yanıt alıyor; 0 sessiz düşürme.
- E2E: `core/login_ok`, `core/login_badpw`, `core/char_create_rules`, `core/persist_restart` (iki çalıştırma), `core/no_gm` (`GMSpectatorMode` gönderilmiyor, "M" rozeti yok), `core/topbar_nav`, `core/exit_logout`.

#### WP-LPROG: Tek oyunculu ilerleme, sonuçlar ve derece

**Sahiplik:** `CL/handlers/{singleplay,tutorial,game_result}.cpp`, `CL/sp_rank.*`, `CL/progression.*`, `CL/launch_handlers.*`, `tests/test_sp*.py`, `tests/rank_oracle/`, `tests/autotest/e2e/prog/`, `e2e/sp/*.check`.

**İşler:**
1. L6:
   - `CalcSinglePlayRank` bit bit aynı. Orijinal `SinglePlayRankManager.cpp` fonksiyonu kahin olarak test donanımında derlenir (32-bit float, `-ffp-contract=off`).
   - `cbp_Character_SinglePlay_Result` ve `cbp_Character_Info_SinglePlay_Update`.
   - Günlük sınır ve sıfırlama; bilet bonusu ve tüketimi.
   - `LC_SinglePlayInfo`; `CL_GAMEROOM_RETURN`.
2. L7 tutorial; L16 derece atlama (`CheckCharacterGradeUp`, `cbp_character_receive_rewards`).
3. B için tek oyunculu başlatmada mod doğrulaması (`ModeManager` `_SetDataNormal`), ardından `LD_GameStart` + `LD_PrepareEnter` (ExpRatio / GPRatio 1.0, `CBT_EventEXPGP` oranları; bitmiş oldukları için 0).
4. L5:
   - `HDL_UserGameResult` / `Coop` / `Quarantine`, `SetCharacterUpdate_*`, `cbp_character_Info_update` (fireteam ödül SP'leri dahil).
   - Abuse bayrağı ve S10 politikası.
   - `progress_game_result()` çağrısı.
   - DL oyun sonunda tek oyunculu oyun durumu kapanır.

**Kabul:**
- Kahin testi: 10,000 rastgele girişte rank çıktısı orijinal fonksiyonla aynı.
- E2E:
  - `prog/grade_up`: EXP ürünü etkinleşir → `LC_CharUpdateGrade` → `wait-popup LevelUp` → inbox'ta derece ödülleri.
  - `sp/daily_cap`: altıncı ödüllü sonuçta kalan sayaç 0 ve ödül yok; `--now +1g` sonrası sayaç yeniden 5.
  - `sp/abandon`: sayaç düşer, bilet tükenir.
  - `prog/trn_repeat`: ikinci tamamlamada ödül yok.
  - `prog/b_result` (T2a): TDM sonucu sonrası `DL_UserGameResult` loglanır, EXP S10'a göre değişir, `LC_CharUpdate` gönderilir.

#### WP-LINV: Envanter, inbox, etkinleştirme, eşya kullanımı

**Sahiplik:** `CL/handlers/{inventory,equip,store,item_use,lifecycle}.cpp`, `CL/inventory.*`, `CL/product_activation.*`, `tests/test_inv*.py`, `tests/autotest/e2e/inv/`.

**İşler:** L8, L9, L11 (6 etkinleştirme türü; T1 için önce `_to_exp` ve `_to_gp_only`), L15. Ayrıca `LC_INVEN_ITEM_SUPPLY` ve `LC_NEW_INBOX_PRODUCT`.

**Kabul:**
- Python: her etkinleştirme türünden örnek ürün; süre bitimi taraması (`--now`).
- E2E:
  - `inv/equip_persist` (kuşan, yeniden başlat, aynı ekipman);
  - `inv/mod_attach`;
  - `inv/inbox_activate_exp`;
  - `inv/sellback` (`wait-popup Discard` / `DiscardConfirm`, GP artar);
  - `inv/item_expiry` (`wait-popup ExpiredItem`);
  - `inv/fn_namecolor`.

#### WP-LSHOP: Mağaza, katalog, kasalar

**Sahiplik:** `CL/handlers/{shop,shop_lists,purchase,box,myst,roulette,coupon,forge}.cpp`, `CL/shop.*` (CAE ayrıştırıcısının yerine), `CL/gacha.*`, `MacPort/cae-lobby/data/*.compressed` (silinir), `tests/test_shop*.py`, `tests/autotest/e2e/shop/`.

**İşler:** L10, L12, L13, L14. CAE kaynaklarını sil (`DEFAULT_RIFLE=26852` dahil). Açılışta katalog-REZ denetimi (WP-LCORE yükleyicisi üzerinden).

**Kabul:**
- Python:
  - her ConsumeType için satın alma; GP farkı fiyata eşit; aynı ürün ikinci kez alınabiliyor;
  - gacha: 100,000 çekilişte ki-kare testi `Percentage`'a uyuyor; sabit bir turda `_GachaPop` portuyla aynı dizi;
  - `CL_SHOPVIEW` 4,201 kaydı `CBT_TableVersion` sürümüyle döndürüyor.
- E2E:
  - `shop/buy_gp` (`wait-popup BuyItemBox` → onay → eşya envanterde → yeniden başlatma sonrası da);
  - `shop/cart_multi`, `shop/rental_expire`, `shop/gacha_open`, `shop/myst_choice`;
  - `shop/coupon_invalid` (`MessageBox`);
  - `shop/sp_ticket_silver`: Silver bileti GP ile al, BDM'de kullan, rank bonusu.

#### WP-LROOM: Mod listesi, odalar, kanal, sohbet, seçenekler

**Sahiplik:** `CL/handlers/{mode,room,channel,chat,options,quickjoin}.cpp`, `tests/test_room*.py`, `tests/autotest/e2e/room/`.

**İşler:** H7 (CLR_Mode üretimi), L19, L20. Gizli çift listesi WP-MODES'tan gelir. B modları tek oyunculu oda oluşturmada kabul edilir.

**Kabul:**
- `CLR_Mode` baytları `CBT_MapOpen` (k3) verisinden üretilenle aynı.
- E2E: `room/lobby_rooms`, `room/multi_refused`, `room/quickjoin_noroom` (`wait-popup QuickJoinResult`), `room/options_persist`, `room/chat_echo`, `room/wordfilter`.

#### WP-LLIVE: Görevler, başarımlar, etkinlikler, sosyal

**Sahiplik:** `CL/handlers/{quest,achieve,bingo,seed,events,social,clan,mgm,ranking,ladder,gm}.cpp`, `CL/achieve.*`, `CL/quest.*`, `CL/live_progress.*`, `tests/test_live*.py`, `tests/autotest/e2e/live/`.

**İşler:** L17, L18, L21, L22 (S15 politikası).

**Kabul:**
- Python: her sosyal ve etkinlik isteğine orijinal biçimde yanıt.
- E2E:
  - `live/clan_none`, `live/rank_open`, `live/ladder_hidden`, `live/messenger_empty`, `live/startmenu_sweep`, `live/charinfo_tabs`;
  - `live/nohang_sweep` yeşil (T3 kapısı);
  - `live/weapon_quest_progress` (T2 sonrası: B maçında silah görevi ilerliyor).

#### WP-SHELL: Sunucu kabuğu, ObjectDS, test kancası

**Sahiplik:** 4.1'deki shell yamaları; yeni `mk/object_ds.mk`; `native/data/dserver_cfg/**` (DS cfg setinin kopyası); `game/sptest/**`.

**İşler:**
1. `make object-ds` → `build/game/ObjectDS.dylib`. Tanımlar `Object.vcproj` Final_BR'dekiler (`DSERVER_OBJECT`). Kaynak listesi `Object_Client` artı `MMRCalculateMgr.cpp` ve `CrouchSpamPenaltyCFG.cpp`.
2. `DSERVER_OBJECT` bloklarının in-process denetimi (H2); her sapma `// EXT:` ile belgelenir.
3. 3.3'teki çağrı noktaları (weak).
4. `game/sptest`: `CA_AUTOTEST=1` olmadan kayıt olmaz ve hiçbir kod yolu çalışmaz.
5. SP SETWORLD ayrıştırıcısının `#EXT1` sonrası satırları yok saydığını doğrula. Saymıyorsa host A'da uzantıyı keser (WP-LOCALHOST).

**Kabul:**
- `nm ObjectDS.dylib` `CCombatMissionMgr::Update`, `CCTFMissionMgr` vb. stub olmayan tanımları içeriyor.
- `ca_server_test --module ObjectDS --mode TDM --map 29` yüklüyor; `InitGameType +MissionMode: TDM`; 30 s simülasyon; çıkış 0.
- A smoke yeşil.
- Env değişkeni olmadan `sptest` kaydı yok (log denetimi).

#### WP-LOCALHOST: Host tarafı LocalDServer

**Sahiplik:** `engine/sys/mac/localhost/**`, `patches/ENGINE/runtime/client/src/clientshell.cpp.patch` (devir), `patches/GAME/ClientShellDLL/CombatArms/CBAConnectionMgr.cpp.patch` (devir), `engine/tools/ca_localhost_test.cpp`.

**İşler:**
1. **Spike B1.** Bir B modu SP odasından `IsSinglePlay=FALSE` + `ObjectDS` ile başlatılıyor ve bitiyor. İstemcinin oyun sonu akışı (sonuç ekranı → bekleme odası) izlenir ve gerekli istemci düzeltmeleri WP-CLIENTBOT'a iş olarak yazılır. Spike başarısızsa 1.6 alternatifi koordinatöre raporlanır.
2. `StartupLocal` kancası: sınıf tespiti (1.3), SP bayrağı, modül seçimi, cfg kökü, LD bekleme (2 s).
3. TiDServer'ın ilgili parçalarının portu:
   - `ProcessLaunch` (`1205-1420`): DG → `SERVERSHELL_*`;
   - konsol değişkenleri (`876-939`);
   - `ShellMessageFn` ayrıştırması (`1492-1690` + `FillCommonResult` / `FillModeResult`).
4. LaunchServer CRC'sinin portu: UID / SID / RoomUserKey / takma ad + ekipman karşılaştırması (`CBAPlayerObj.cpp:5503-5560`).
5. `IServerAppHandler` kurulumu. A'da her şeyi düşürür (S11).
6. Launch kanalı istemcisi (10003, yeniden bağlanma).
7. `CreateWorldCmd` `#EXT1` uzantısı.
8. B için 20 Hz sabit adım seçeneği (S12) ve fark ölçümü.

**Kabul:**
- `ca_localhost_test`: sahte bir Launch sunucusu `LD_*` gönderir. Headless in-process sunucu `ObjectDS` ile TDM map 29'u açar. `sptest end_match` üretilen `USER_GAME_RESULT` metni beklenen alanlara ayrışır. `DL_UserGameResult` boyutu `Protocol_Launch.h` ile aynı.
- A testi: `Object.dylib` ile SCOP oynanırken köprü 0 mesaj iletiyor.
- Dosya açma izi (`CA_TRACE_OPEN=1`): A maçında `..\event.cfg` çözülmüyor, B maçında `Resources/DServerCfg/Event.cfg` açılıyor.
- E2E `modes/TDM_29` (WP-BOTS ve WP-CLIENTBOT ile birlikte).

#### WP-BOTS: Bot roster'ı ve AI çekirdeği

**Sahiplik:** 4.1'deki AI ve BDM yamaları; `game/botctl/**` (roster ve adaptör iskeleti; plugin mantığı yok).

**İşler:**
1. `CBotRosterMgr`'ı BDM'den çıkar; BDM bayt bayt aynı kalır (spawn dizgeleri, 7 s respawn, sohbet).
2. İki takımlı listeler; FFA benzersiz takım kimlikleri; genel bot öldürme kredisi (`CDestructible::GetTeam` BDM/BTRN dönüşümü kalkar); BOTRESPAWN roster'lı her mod için; tur modlarında respawn bastırma API'si; bot farkında sayım yardımcıları.
3. Botlu çiftler için AI bute yükleyici kuralı (2.3); Coop NPC'leri + bot birleşik dosyası.
4. Olay yakalama çağıran tarafta (3.3).
5. AI sadakati: B25 (`clock`), `GetTickCount` duvar saati, `UpdateRunaway` sapma belgesi, `CA_AI_TRACE`.
6. `[AIStartNodeList]` aynı dünyanın `_B.GMS` dosyasından okunur.

**Kabul:**
- `sp/bdm_*` değişmeden yeşil.
- Spawn dizgesi logu BDM'de önceki sürümle aynı.
- `ca_server_test` TDM map 29'da 4'e 4 bot (sptest roster): 120 s simülasyonda iki yönde de öldürme var.
- FFA map 29'da 6 bot: bot-bot öldürmeleri var.
- `CA_AI_TRACE` iki koşuda aynı tohumla aynı.

#### WP-CLIENTBOT: İstemci bot sunumu ve B oda arayüzü

**Sahiplik:** 4.1'deki istemci yamaları.

**İşler:**
1. `IsBotGameType()` / `HasBots()` yüklemi 22 kapının yerine geçer; BDM ve BTRN'de davranış aynı kalır.
2. `CreateBotInfoList`: iki takım ve FFA; tek seferlik kısıt kalkar; seviye havuzu sınırları.
3. `MID_BOT_ADDED/REMOVED` işleme.
4. `GetModeList(…, true)` B modlarını `LocalBotModes` ile listeler. SP oda arayüzü eşlemesi: oyuncu sayısı → bot sayısı, zorluk → BotLevel, hedef → öldürme veya tur.
5. BTRN `IsHostGame` tuhaflığı korunur.
6. Spike B1'in istemci bulguları.

**Kabul:**
- B testlerinde skor tablosunda bot satırları, kill feed ve deadcam görünüyor (ekran görüntüsü + log).
- BDM ekran görüntüleri önceki referansla eşikte.
- `room/b_mode_list`: single sekmesinde B modları listeleniyor ve kendi haritaları seçilebiliyor.

#### WP-MODESA: 1:1 tek oyunculu modların doğrulanması

**Sahiplik:** 4.1'deki Coop ailesi ve Tutorial yamaları; `TutorialModePopup` yaması; `tests/autotest/e2e/sp/*.txt`.

**İşler:**
- Training, BTRN, BDM 7×3, SCOP 6×3 (IFS, CF2 dahil):
  - AI sayısı ve spawn temposu;
  - NPC yetenek zamanlaması;
  - CF2 bitiş sineması;
  - sonuç ekranı;
  - Wine referanslarıyla karşılaştırma (WP-REF yöntemi).
- Doğal oyun duman testleri: BDM'de `test-endmatch` olmadan 3 dk oyun, kill feed'de AI öldürmeleri; SCOP Cabin Fever'da bir tam dalga.

**Kabul:** T1'in testleri.

#### WP-MODES: B modlarının kuralları

**Sahiplik:** 4.1'deki mission manager ve hedef nesnesi yamaları; `game/botgoals/**` (yeni hedef sınıfları; enum eklemelerini WP-BOTS sözleşmeyle yapar); `CL/data/master/hidden_pairs.json`; `tests/autotest/e2e/modes/`.

**İşler:**
1. Süpürme (H8): BR'nin açtığı her (mod, harita) çifti `ObjectDS` ile headless yüklenir. Yüklenmeyenler gizli listesine girer.
2. Mod başına:
   - bot farkında sayım; `OnAIHumanFragged` / `OnPlayerFraggedByBot` override'ları;
   - `MID_BOT_CREATE_LIST` → roster;
   - respawn kuralı;
   - hedef nesnelerinin botu kabul etmesi;
   - yeni hedef sınıfları.

   Sıra: T2a TDM → T2b TSV, VTDM, LMS, FFA, VWRM → T2c COOP (çok oyunculu kurallar), SQM, SQM2 → T2d TMM, SBT, CTF, HQM, BNT, ESC, QRT → T2e SFM, HG ve üretilmiş nav haritaları.
3. Abuse kontrollerinin S10'a göre davranışı belgelenir.

**Kabul:** her mod için en az bir navigasyonlu haritada `modes/<KEY>_<map>`:
- `InitGameType +MissionMode: <KEY>` ve `server module ObjectDS`;
- her iki takımda beklenen sayıda bot;
- doğal tur sonu ya da `test-endmatch`;
- `DL_UserGameResult`, sonuç ekranı, bekleme odası;
- **ikinci maç** (modül yeniden yükleme);
- A smoke yeşil.

#### WP-NAV: Navigasyon

**Sahiplik:** `game/nav/**`, `engine/tools/ca_navgen.cpp`, `native/data/ainav/**`, `tests/test_nav*.cpp`, `tests/autotest/e2e/nav/`.

**İşler:**
1. **Spike N1 (kapı).** OilRig'de AIVolume'lar kaldırılır, döküm çalışma zamanında yeniden enjekte edilir (`PostStartWorld` başında; `CF_CLASSONLY` lite nesne yolu ve `LiteObjectMgr::AddObject` doğrulanır). `FindPath` sonuçları aynı olmalı.
2. Üreteç:
   - 48 birimlik ızgarada `IntersectSegment` ile zemin örneklemesi;
   - katman başına en büyük kutular;
   - tipli hacimler (stairs, ledge, ladder, jump);
   - bir AIRegion;
   - GameStartPoint'lerden takım patrol halkaları;
   - çıktı `Game/AINav/<MAP>.txt`.
3. Doğrulama: komşu sayısı 16'yı geçmez, yalıtılmış hacim yok, her başlangıç noktasına ulaşılabiliyor.
4. Hata ayıklama görünümü yalnız `CA_CONFIG=release`.

**Kabul:**
- N1 sonucu kayda geçirildi (geçti ya da kaldı; kaldıysa üreteç işi durur, 0.3/7 kullanıcıya sorulur).
- Üretilen her harita doğrulamadan geçiyor.
- `nav/tdm_<map>`: botlar 120 s içinde GameStartPoint'lerin en az %80'ine ulaşıyor.

#### WP-PKG: Paketleme

**Sahiplik:** `package/**` (devir).

**İşler:**
- Bundle içeriği: cae-lobby, `master/`, `DServerCfg/`, `ObjectDS.dylib`.
- Launcher argümanları: `--launch-port`, `--state`, `--log`.
- İlk çalıştırma: durum dizini ve varsayılan `lobby.ini`.
- Durum yedekleri (5 döner kopya) ve şema göçü.
- Açılışta manifest denetimi.
- codesign, dmg.

**Kabul** (`package/test_package.sh`):
- Temiz AppSupport ile ilk açılış: giriş ekranı açılıyor, durum dosyası oluşuyor.
- Paketli uygulamada `sp/smoke` yeşil.
- Cmd+Q lobby'yi de durduruyor; yetim süreç kalmıyor.
- Lobby öldürülünce istemci orijinal bağlantı koptu davranışını gösteriyor (`drop_lobby_lost`).
- Eski şemalı bir durum dosyası göçle açılıyor.

#### WP-BOTCTL: Bot kontrolü (T5, kullanıcıyla)

**Sahiplik:** `engine/sys/mac/botctl/**`, `game/botctl/adapter*`, `game/botgoals/AIGoalExternal.*`, `tools/botctl/**`, `tests/autotest/e2e/botctl/`.

**İşler:** bölüm 3.

**Kabul:**
- 3.10'daki 1:1 ölçütleri.
- `botctl/move_node`: bot verilen düğüme 30 s içinde ulaşıyor.
- `botctl/release`: hedef orijinal goal'a dönüyor.
- `botctl/reload`: iki maç arka arkaya, plugin durumu korunuyor, işaretçi hatası yok (ASan koşusu).
- `botctl/socket`: Python örneği bağlanıyor ve komut veriyor.

### 4.5 Dalgalar ve paralellik

| Dalga | Ne zaman | Paralel WP'ler | Not |
|---|---|---|---|
| D0 | Hemen (PLAN_1TO1 ile paralel) | WP-SPDATA; WP-SP0'ın lobby dışı işleri | Prototip kurtarma bekletilmez. |
| D1 | WP-EMU kabulünden sonra | WP-SP0 (cae-lobby bölme), WP-LCORE | Lobby işi native işten bağımsız. |
| D2 | PLAN_1TO1 M4-M5 sonrası | WP-SPTEST, WP-MODESA, WP-LPROG (SP kısmı), WP-LINV (inbox ve etkinleştirme), WP-SHELL (ObjectDS derlemesi M4'ten önce başlayabilir) | T1 kritik yolu. |
| D3 | T1 sonrası | WP-LOCALHOST, WP-BOTS, WP-CLIENTBOT, WP-LSHOP, WP-LROOM | T2a kritik yolu: LOCALHOST + BOTS + CLIENTBOT + MODES (TDM). |
| D4 | T2a sonrası | WP-MODES, WP-NAV, WP-LLIVE | |
| D5 | T3 sonrası | WP-PKG | |
| D6 | Kullanıcıyla | WP-BOTCTL | |

---

## 5. Kilometre taşları

Taşlar `T0`-`T5` olarak adlandırıldı; PLAN_1TO1'deki `M1`-`M5` ile karışmasın.

| Taş | Hedef | Gerekenler | E2E kabul |
|---|---|---|---|
| **T0** | Temel hazır | PLAN_1TO1 M5, WP-SP0, WP-SPDATA, WP-LCORE (L1-L4, L23-L24) | `make e2e S=1to1` ve `S=core` yeşil. `bak2json --check` 0. Yeniden başlatmada karakter kalıcı. Her CL isteği bir yanıt alıyor. |
| **T1** | **Bütün native tek oyunculu modlar 1:1** | WP-MODESA, WP-LPROG (L6, L7, L16), WP-LINV (inbox, `_to_exp`, `_to_gp_only`), WP-SPTEST | `make e2e S=sp`:<br>- `trn_complete`, `btrn_complete`;<br>- `bdm_{2,11,19,20,28,29,33}_{n,h,x}` (21 test);<br>- `scop_{13,18,25,34,48,53}_{0,1,2}` (18 test);<br>- `daily_cap`, `abandon`, `prog/grade_up`, `prog/trn_repeat`.<br>Her maçta: `wait-state GS_PLAYING`, sonuç ekranı, `CLR_SinglePlayEnd` rank 1-5 (sıfırdan farklı), ödül ürünleri inbox'ta, kalan sayaç azalıyor. Doğal oyun duman testleri (BDM 3 dk, SCOP bir dalga). |
| **T2a** | B altyapısı + TDM | WP-SHELL, WP-LOCALHOST, WP-BOTS, WP-CLIENTBOT, WP-MODES (TDM), WP-LPROG (L5) | `modes/TDM_{2,11,19,20,28,29,33}`, `prog/b_result`, A smoke. |
| **T2b** | Eleme ve FFA ailesi | WP-MODES | `modes/{TSV,VTDM,LMS,FFA,VWRM}_<nav'lı harita>` |
| **T2c** | COOP çok oyunculu kuralları, SQM, SQM2 | WP-MODES, WP-LPROG (Coop sonucu, fireteam ödülleri) | `modes/COOP_{27,37,64}`, `modes/SQM_30`, `modes/SQM2_38` |
| **T2d** | Hedefli modlar | WP-MODES (yeni hedefler) | `modes/{TMM_19,SBT_19,CTF_<n>,HQM_<n>,BNT_<n>,ESC_29,QRT_<n>}` |
| **T2e** | **Her çok oyunculu mod yerelde botlarla** | WP-NAV (N1 kapısı geçtiyse), WP-MODES | SFM ve HG dahil, BR'nin açtığı ve gizli listede olmayan her (mod, harita) çifti için en az yükleme ve 60 s botlu oyun duman testi (`modes/sweep_play`). |
| **T3** | **Tam lobby sadakati** (mağaza, envanter, ilerleme) | WP-LSHOP, WP-LINV (tamamı), WP-LROOM, WP-LLIVE, WP-LPROG | `make e2e S=core,inv,shop,room,live,prog` yeşil. `live/nohang_sweep` yeşil: her ekran ve popup 10 s içinde açılıp kapanıyor. Python lobby testlerinin hepsi yeşil. |
| **T4** | **Paketleme** | WP-PKG | `package/test_package.sh` ve paketli uygulamada `sp/smoke`, `modes/TDM_29`, `shop/buy_gp`. |
| **T5** | Bot kontrolü (kullanıcıyla) | WP-BOTCTL | `make e2e S=botctl`, 3.10 ölçütleri. |

İstenen sıra şuydu: tek oyunculu → çok oyunculu modlar botlarla → lobby sadakati → paketleme. Kabul bu sırayla yapılır. Ancak lobby WP'leri (D1-D3) native işten bağımsız olduğu için baştan paralel yürür. T1 lobby'den yalnız tek oyunculu zincir için gereken parçaları öne çeker.

---

## 6. Riskler

| # | Risk | Etki | Önlem | Sahip |
|---|---|---|---|---|
| R1 | **Tek tam DB yedeği kaybolur.** `.bak` dosyaları git'te değil; prototip geçici dizinde. | Bütün statik veri kaybolur. | WP-SPDATA işi 0 bugün yapılır. JSON git'e girer. Manifest SHA'ları. Kullanıcıya repo dışı yedek önerilir. (Daha önce `git filter-branch` oyun verisini silmişti.) | WP-SPDATA |
| R2 | **A ve B karışır.** `ObjectDS` ya da DServer cfg'leri tek oyunculu maça sızar. | 1:1 tek oyunculu bozulur; fark sessizce oluşur. | S6, S7, S11; dosya açma izi testi; her birleştirmede A smoke. | WP-LOCALHOST, WP-SHELL |
| R3 | **Abuse ve ödül politikası "1:1" sanılır.** | Yanlış beklenti. | S10 belgeli, `bot_match_rewards` ayarı, kullanıcı kararı (0.3/1). | WP-LPROG |
| R4 | **B istemci oyun sonu akışı SP odasında çalışmaz.** | B modları bitişte takılır. | Spike B1 en önce yapılır. Başarısızsa 1.6 alternatifi. | WP-LOCALHOST |
| R5 | **Çalışma zamanında AIVolume enjeksiyonu çalışmaz** ya da tipli hacimler üretilemez. | 47 harita botsuz kalır. | N1 kapısı; çalışmazsa yalnız navigasyonlu haritalar oynanır ya da LithTech araçlarıyla elle yazım (kullanıcı kararı). | WP-NAV |
| R6 | **Hedefli modlarda bot davranışının referansı yok.** | 1:1 olamaz, kalite belirsiz. | Uzantı etiketi; önce TDM ailesi; hedefler basit tutulur; kullanıcıyla bot kontrolüne bağlanabilir. | WP-MODES |
| R7 | **Object.dylib her maç yeniden yükleniyor**; işaretçiler ve statik durum geçersizleşir. | Plugin çökmesi, sızıntı. | S16; kararlı kimlikler; `botctl/reload` ASan testi. | WP-BOTCTL |
| R8 | **`DSERVER_OBJECT` kodu in-process'te varsayımları bozar**: antihack, HackLog dosya yolları, VoteKick, legacy paket. | B maçında kopma ya da çökme. | H2 denetim listesi; `ca_server_test` her B modu için; isteğe bağlı Wine `Object.lto` kahini. | WP-SHELL |
| R9 | **Tick hızı farkı** (33 ms değişken / 20 Hz sabit). | B kurallarında zamanlama farkı (round timer, isabet). | S12; 20 Hz sabit adım seçeneği; fark ölçümü belgelenir. | WP-LOCALHOST |
| R10 | **AI sadakati**: B25 `clock()`, `UpdateRunaway` yaması, FP, `rand` durumu. | Bot ve NPC davranışı Windows'tan farklı. | `CA_AI_TRACE` + Wine karşılaştırması; sapmalar belgelenir. | WP-BOTS, WP-MODESA |
| R11 | **cae-lobby kapsamı patlar** (~250 mesaj, ~320 prosedür). | Takvim kayar. | Önce fail yanıt tablosu (asılı kalan UI yok); sonra öncelik sırası: T1 zinciri, mağaza ve envanter, gerisi. Prosedür adıyla port, satır satır gözden geçirme. | WP-LCORE |
| R12 | **Tel yapı boyutu hataları.** | İstemci yanlış alan okur ya da çöker. | WP-EMU denetleyicisi; `launch_proto` boyut assert'leri; `test_native_decode.py`. | WP-LCORE |
| R13 | **Zaman ve gün sınırı hataları.** | Günlük sınır ve süre bitimi yanlış. | S14 tek zaman tabanı; `--now` ile gün geçişi testleri. | WP-LCORE |
| R14 | **BR verisi tuhaflıkları**: Portekizce metinler, eksik GMS kombinasyonları, kurcalanmış `ATTRIBUTES.rez.bak`, boş ödül tabloları. | Hatalı içerik. | Açılışta REZ denetimi; gizli çift listesi; 0.3/4. | WP-SPDATA, WP-MODES |
| R15 | **Odak duraklaması** bot ve test oturumlarını dondurur. | Testler zaman aşımına düşer. | Autotest offscreen + `alwaysfocused 1` yalnız test ve geliştirici ayarında. | WP-SPTEST |
| R16 | **Disk** (~45 GB boş): iki Object derlemesi ve paralel worktree'ler. | Derleme durur. | Birleşen worktree'ler silinir; APFS klonları; `BUILD` dizinleri temizlenir. | Derleme |
| R17 | **Test belirlenimsizliği** (AI rastgeleliği, maç süresi). | Kırılgan E2E. | `test-endmatch` kancası; tohum; doğal oyun testleri ayrı ve toleranslı. | WP-SPTEST |
| R18 | **Yerel saldırı yüzeyi** (lobby portları, bot soketi). | Başka süreç komut verebilir. | Yalnız `127.0.0.1`; soket 0600 ve kullanıcı dizininde; Launch kanalında bağlantı başına başlangıç belirteci (launcher ortam değişkeniyle iletir). | WP-LCORE, WP-BOTCTL |
| R19 | **Jukebox** (kullanıcı MP3'leri, `BGMUserProfile.cpp:209-272`) native ses katmanında çalışmayabilir. | Seçenekler ekranında eksik özellik. | WP-MEDIA'ya iş: `media/jukebox_list` testi (MP3 bırak → Options/Sound'da listeleniyor → lobby'de çalıyor). | WP-MEDIA (PLAN_1TO1) |
| R20 | **1:1 tek oyunculu ilerleme kullanıcıya yavaş gelir** (günde 5 ödül, Gold bilet NX ister). | Memnuniyet. | Kararlar kullanıcıya açıkça soruldu (0.3/2); sandbox seçeneği yalnız açıkça seçilirse. | Derleme |