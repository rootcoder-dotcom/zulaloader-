Zula Internal Enjeksiyon + Kernel Driver
=========================================

KISA TANIM
----------
Zula (FPS/MadByte/Lokum) icin kernel surucu + dogrudan enjeksiyon
(test_inject.exe) + oyuna GOMULU ImGui menu (cheat32.dll).
loader.exe ve overlay.exe (EXTERNAL) KALDIRILDI: tek akis
launcher -> oyun -> MENU OYUNUN ICINDE otomatik acilir; hicbir yardimci
pencere/kolsol gorunmez (injector gizli calisir ve bittikce kapanir).

ORTAM GEREKSINIMLERI
--------------------
- Windows 11 x64
- Visual Studio 2022 (C++ workload)
- WDK (Windows Driver Kit) 10.0.22621.0
- Test-signing KAPALI (bcdedit /set testsigning off)
- nointegritychecks AÇIK (bcdedit /set nointegritychecks on)
- Secure Boot KAPALI (opsiyonel)

IMZALAMA STRATEJISI
-------------------
1. Test-signing kapat (tek seferlik, UAC gerekir; otomatik reboot YOK):
   bcdedit /set testsigning off
   bcdedit /set nointegritychecks on
   bcdedit /set integrityservices disable
   (yeniden baslatmayi elle yapin)

2. Sertifika akisi (sign.bat, imzalama sirasi bozulmaz):
   a) certs\zula.cer sertifikasi uretilir (makecert veya hazir cer)
   b) certutil ile LocalMachine\Root ve TrustedPublisher store'a eklenir
   c) signtool sha256 + DigiCert RFC3161 timestamp ile imzalar
      signtool sign /v /s My /n "<sertifika>" /fd sha256
           /tr http://timestamp.digicert.com /td sha256 build\zuladrv.sys

3. run_redeploy.bat (tek komutta yeniden dagitim):
   sc stop BEDaisy  ->  sign.bat  ->  kdmapper  ->  checkdev.ps1
   NOT: reboot SONRASI driver duser, BEDaisy geri gelir -> her boot'ta
   yeniden calistirilmalidir. Sira ONCELIKLIDIR: BEDaisy durmadan
   kdmapper NtLoadDriver'i 0xc00000022 ile reddeder.

CIHAZ ADI
---------
zuladrv2 (eski "zuladrv" adi reboot'a kadar kilitli kalabilir).
Erisim: \\.\zuladrv2 acilamazsa \\.\GLOBALROOT\Device\zuladrv2 denenir.

KURULUM
-------
1. Sürücü kurulumu:
   sc create zuladrv type= kernel binPath= C:\zula\zuladrv.sys
   sc start zuladrv

   NOT: Sürücü yüklendikten sonra reboot gerekli olabilir.
   Reboot yerine kdmapper kullanabilirsiniz.

2. Kurulum + otomatik akis (loader/overlay KALDIRILDI):
   install.bat     -> C:\zula\test_inject.exe + cheat32/64.dll + surucu kopyasi

   Akis:
   - C:\zula\test_inject.exe   (cift tikla = KONSOL modu: dev arac penceresi,
     banner + ENTER akisi, oyun beklemede donen spinner, iptal: q,
     bitiste renkli ozet + ENTER ile cikis)
   - C:\zula\test_inject.exe --auto   (GIZLI: pencere/konsol YOK,
     log: C:\zula\inject.log)
   - oyunu SEN baslatirsin (launcher'i kendin ac; UAC onayi da ona ait)
   - zula.exe hazir olur olmaz ZAMANLI PENCEDE enjekte eder
     (modul >= 40 && d3d9 henuz YOK) ve program KENDI KENDINE KAPANIR
     (--auto) ya da ozeti gosterip ENTER ile kapanir (konsol)
   - MENU OYUNUN ICINDE otomatik acilir; INSERT kapatir/acar
   - izleyici acik kalirsa oyun kapanirsa yeni oyunu bekler
     (yeniden baslamak gerekmez); iptal: q (konsol) / END (--auto)

   NOT (UAC): zula_launcher.exe manifesti `requireAdministrator` - oyunu
   launcher ile acmak zaten bir UAC onayi ister; injector elevated degil
   (GLOBALROOT fallback'i yeter).

DERLEME
-------
1. WDK ile kernel sürücü:
   a) VS Developer Command Prompt (x64) açın
   b) cd c:\Users\Baran\Desktop\zula
   c) build_driver.bat
   d) build\zuladrv.sys dosyasını C:\zula\ klasörüne kopyalayın

2. Enjeksiyon + internal DLL:
   a) VS Developer Command Prompt (x64) açın
   b) cd c:\Users\Baran\Desktop\zula
   c) build.bat   (3 hedef: test_inject.exe, cheat64.dll, cheat32.dll)

   Veya manuel:
   cl /nologo /std:c++17 /EHsc /O2 /MT /DNDEBUG /I src src\test_inject.cpp /Fo:build\ /Fe:build\test_inject.exe /link /SUBSYSTEM:CONSOLE advapi32.lib user32.lib
   cl /std:c++17 /EHsc /O2 /MT /LD /DNDEBUG /I deps\imgui /I deps\imgui\backends /I deps\minhook\include /I src src\cheat.cpp deps\imgui\*.cpp deps\imgui\backends\imgui_impl_win32.cpp deps\imgui\backends\imgui_impl_dx9.cpp deps\minhook\src\*.c d3d9.lib /OUT:build\cheat32.dll

   NOT: build.bat x64 sonrasi otomatik vcvars32 ile x86 (WOW64) derler;
   zula.exe 32-bit -> cheat32.dll zorunlu (machine 0x14C / PE32).

DX9 HOOK TEKNIGI (kesinlesen, test edildi)
-------------------------------------------
Zincir: Direct3DCreate9/Ex (.text MinHook) -> CreateDevice(16) (.text MinHook)
      -> device Reset(16)/Present(17) (.text MinHook) -> ImGui -> INSERT menu

KURAL: COM nesnesinin vtable ISARETCISINI CEVIRMEK YASAK (mod 10).
   *(void**)d3d = kopyaVtable   -> 2 kosuda da surec 1-2 sn icinde oldu
   (ifc=00BA5AE0/00B09D20 yakalandi, 1 sn sonra 0x00000000, hk_CreateDevice
   hic loglamadi). Muhtemel sebep: BE/oyun vtable adresini dogruluyor.
   Dogru yontem: slot 16'nin ISARET ETTIGI adres (.text) MinHook ile yamalanir;
   vtable tablosu ve isaretcisi DEGISMEZ. Gerekli mekanizma ayni: Direct3DCreate9
   .text yamasi 60 sn guvenli kanitlanmisti.

vtable indeksleri (d3d9.h'den sayildi, kesin):
   IDirect3D9::CreateDevice=16, IDirect3D9Ex::CreateDeviceEx=20,
   device Reset=16, Present=17, EndScene=42

faz 9  = yalnizca yakalama + log (vtable'a dokunulmaz) -> 60 sn yasadi (kontrol)
mod 10  = kopya vtable isaretci cevirme                -> OLDURDU (suclu)
mod 11  = .text MinHook (aktif)                        -> tam zincir calisiyor

SIGN.BAT YETKISI (kanitlandi)
------------------------------
sign.bat YONETICI yetkisi GEREKTIRIR:
   elevated  -> /sm /s My ile sertifika bulunur, imzalama OK
   normal    -> "No certificates were found" (machine store private key
                erisimi high-integrity S-1-16-12288 ister)
Yani run_redeploy.bat her zaman elevated calismalidir:
   Start-Process cmd.exe -ArgumentList '/c',"...run_redeploy.bat" -Verb RunAs

KULLANIM (INTERNAL - oyuna DLL girilir, yardimci pencere YOK)
-------------------------------------------------------------
Mimari: surucu IOCTL + kernel MANUEL_MAP ile cheat32.dll oyuna girer;
menu ImGui ile oyunun kendi DX9 zincirinde cizilir. Ayri surec/overlay
YOK (EXTERNAL tamamen kaldirildi).

1. Surucu (elevated, UAC onayi; reboot SONRASI her seferinde):
   run_redeploy.bat        -> sign + kopya + kdmapper + dogrulama

2. Kurulum:
   install.bat -> C:\zula\test_inject.exe + cheat32/64.dll + zuladrv.sys

3. Enjeksiyon (cift tikla = KONSOL modu; --auto ile GIZLI - hic gorunmez):
   C:\zula\test_inject.exe          konsol: banner + ENTER + spinner + ozet
   C:\zula\test_inject.exe --auto
      oyunu BEKLER (launcher'i sen acarsin), `modul >= 40 && d3d9 yok`
      penceresinde enjekte eder, C:\zula\inject.log yazar, basarili
      olunca KENDI KENDINE KAPANIR (arkada surec kalmaz).
      Bayraklar:
        --pid <pid>       mevcut surece dogrudan enjeksiyon (test)
        --list <pid>      PEB32 modul listesi
        --mod <ad> <pid>  tek modul sorgusu
        --unload          cihaz symlink'ini birak
      Bekleme iptali: END

4. Menü: oyunun icinde OTOMATIK acilir (ImGui hazir olur olmaz).
   INSERT ac/kapat; hotkey thread GetAsyncKeyState ile odaktan bagimsiz
   yakalar.

Kanit (04.12.2026, programsiz): launcher -> zula.exe pid 8760 ->
pencere modul=40 (d3d9 YOK) -> manual map 755200 bayt -> "device .text
hook Reset/Present" -> "ImGui hazir" -> "menu otomatik acildi";
inject.log: BASARILI (hata=0); ekran: menu oyunun icinde, pencere yok.

HATA KODLARI
------------
0 = basarili, 1 = hata (surucu/enjeksiyon), 2 = durum yok (oyun/cihaz yok)

INTERNAL AKIS + ZAMANLAMA DIYAGRAMI
-----------------------------------
- INSERT: Menüyü aç/kapat (auto modda oyun icinde OTOMATIK acilir)
- END: DLL'den çık ( unload )
- Aimbot tuşu: Sağ tık (ayarlanabilir)
- FOV çemberi: Aimbot açıldığında görünür

  DIYAGRAM (02.12.2026 olcumu): Direct3DCreate9 oyunun ILK acilisinda bir kez
  cagirilir. Enjeksiyon d3d9.dll yuklendikten SONRA yapilirsa hook hic
  tetiklenmez ve hk_Present9'daki sayac 0 kalir. Zamanlama penceresi:
  `modul >= 40  VE  d3d9.dll HENUZ YOK` (test_inject bu kosulu bekliyor).
  Kanit: 19 dk gecikmeli inject -> present 0; pencere icinde inject ->
  `present 120/240/360` + `ImGui hazir` + hotkey thread aktif.
  INSERT artik hotkey thread'dedir (GetAsyncKeyState): WM_KEYDOWN yalnizca
  odakli pencereye gider, konsol/launcher ondeyken oyun tusu gormezdi.

MENÜ SEÇENEKLERI
---------------
Görsel: ESP, Sadece takim
Aimbot: Aimbot, FOV
Oyuncu: Sekme yok, Mermi, Hiz
Cozucu: Il2cpp çözümleme logları, Yeniden çöz

AYARLAR (C:\zula\cheat.ini)
---------------------------
esp=1
teamOnly=0
aim=0
noRecoil=0
ammo=0
speed=0
key=2
fov=8.0
speedVal=2.5

HATA KODLARI
------------
0: Basarili
3: PATH_NOT_FOUND - zuladrv.sys bulunamadi
5: ACCESS_DENIED - kernel erisim reddedildi
577: IRQL_NOT_LESS_OR_EQUAL - sürücü çakildi
1275: DRIVER_VERIFIER_DETECTED_VIOLATION - verifier algiladi
183: ALREADY_EXISTS - servis zaten var

Geri alma:
sc stop zuladrv
sc delete zuladrv
bcdedit /set testsigning on

IL2CPP COZUMLEME (spec)
-----------------------
*** GERCEK DURUM (159 modul tam liste alindi, 30.11.2026) ***
Oyun Unity/il2cpp KULLANMIYOR: GameAssembly.dll, UnityPlayer.dll, mono*.dll,
il2cpp.dll, Assembly-CSharp.dll process'te HICBIRI YOK (159/159 liste
tamamlandi, --list ile dogrulandi). Motor: acknex.dll + acknexlog.dll
+ ackphysX.dll (kendi motoru, DX9, MSVCR90 donemi).
-> offsets.ini ver= anahtari hic eslesmeyecek; il2_init 120 denemesi
   hep "GameAssembly yok"; yapisal yedek "exportlar eksik" (Unity'ye dayaniyor).
-> ESP/oznitelikler icin hedef acknex motorunun bellek yapisi olmali
   (spec disi, ayri is).
Surec akisi bozulmaz: g_ready=1 + menu INSERT ile acilir, sadece
oznitelikler kapali kalir.

*** ACKNEX A8 COZUM YOLU (Asama 0+1 TAMAM, belge: docs/acknex_anchors.md) ***
- Surum: acknex 8.4.6.1 "A8 Engine" (Gamestudio), x86/PE32 -> WOW64 ana yol.
- Zula.exe acknex'ten yalniz `engine_open` import ediyor (Themida korumali).
- ENGINE_VARS: acknex_base + 0x251770, boyut 0xAF4, .data icinde STATIK (guncel 24.12.2026).
- `camera` EV+0x918 (RVA 0x252088), `me` EV+0x928 (RVA 0x252098),
  `you` EV+0x92C (RVA 0x25209C), `player` EV+0x9B4 (RVA 0x252124),
  `matView` EV+0xA04 (RVA 0x252174), `matProj` EV+0xA0C (RVA 0x25217C),
  `matViewProj` EV+0xA14 (RVA 0x252184), `pd3ddev` EV+0xA9C (RVA 0x25220C).
- Entity listesi (ENGINE_VARS disinda): bas `acknex_base + 0x273E80` (FirstEntity),
  arena min/max slotlari `+0x273E84` / `+0x273E88`,
  `next` = +0x04, ilk dword ust bayti = sinif (0x04/0x05 = entity).
- Aktif VIEW anchor: `*(acknex_base + 0x27FFB8)` (slot render sirasinda dolar,
  kare sonunda sifirlanir; kod `view_anchor()` ile render_view 0x252090 ->
  camera 0x252088 +4 next -> cache yedegini kullanir), ProjectionMatrix `base+0x27FAA8`,
  Viewport `base+0x27FC54`, CameraPos X/Y/Z `base+0x27FC6C/70/74`.
- 120 alanlik ad->offset haritasi: `C:\zula\engine_vars.txt` (dump_vars.ps1).
- 462 export: ent_next, vec_for_ent, vec_to_screen, vec_to_angle, proc_local...
- A8'de pan/tilt RADYAN; lite-C struct alignment 1 byte (/Zp1).

Ana yol: C:\zula\offsets.ini
- Ilk satir: ver=<GameAssembly.dll boyutu>_<ilk 8 bayt CRC>
- dosyadaki ver degeri gecerli GameAssembly ile eslesiyorsa offset seti kullanilir

Eslesmezse YAPISAL COZUM (yedek):
- Assembly-CSharp gorselini tara, MonoBehaviour bonus puani
- SLOT_TOK[6][3] ile slot esleme
- en yuksek skorlu TEK aday secilir, en iyi 3 aday log'a yazilir
- Note("[-] offset seti eski, yapisal cozum") dusurulur

Kurallar (spec):
- resolve() tick'ten CAGRILMAZ: sadece enjeksiyon sonrasi bir kez + menudeki
  "Yeniden coz" butonu
- imza taramasi ile il2cpp fonksiyonu ARANMAZ
- alan basina runtime_invoke YOK
- surum anahtari sabit offset DEGIL

Il2_init bekleme: GameAssembly login/patch sonrasi gelir -> enjeksiyondan
sonra 60 sn bekleme. 60 sn icinde gelmezse il2_init atlanir, menu calisir.

Log dosyası: C:\zula\cheat.log   (Note() her asamaya yazar)
Faz anahtari: C:\zula\phase.txt   (0..7 kontrol testi)

KOD KURALLARI
-------------
- Türkçe yorum/konsol (ç/ğ/ı/ö/ş/ü yerine c/g/i/o/s/u)
- ASCII (no unicode characters)
- Hedef x86 (zula.exe WOW64) - x64 sadece yedek olarak derlenir
- MinHook + ImGui (kaynaktan derlenecek)
- Renderer: DX9 (acknex.dll -> Direct3DCreate9/Ex). d3d9/d3d11/dxgi
  statik import edilmez; d3d11 yolu tamamen silindi.
- PowerShell inline `$` yutulur -> her zaman .ps1/.bat dosyasi kullan
- UAC gereken isler .bat wrapper + Start-Process -Verb RunAs; yuklenen
  cikti dosyaya (deploy_log.txt) yazilir; otomatik reboot YOK

GÜVENLIK
--------
- Sürücü: \Device\zuladrv2 + \DosDevices\zuladrv2 (eski "zuladrv" reboot'a kadar kilitli)
- IOCTL'ler: VERIFY_VERSION, READ_MEMORY, WRITE_MEMORY, GET_MODULE, ALLOC_MEMORY,
  WRITE_MEMORY, CREATE_THREAD, MANUAL_MAP_DLL, UNLOAD
- Manuel map: kernel pool'da ALLOC + WRITE (256 KB parcali) + PEB32 yuruyusu
  + Reloc + Import + RtlCreateUserThread
- WOW64: hedef 32-bit -> CIFT PEB yorumu (PEB32 + PEB64), plausible32, why kodlari
- BE duvari: user-mode OpenProcess/VirtualAllocEx/WriteProcessMemory
  ERROR_ACCESS_DENIED (5) verir -> DLL ONCE kernel uzerinden yazilir
- .pdata / RtlAddFunctionTable YOK (bilincli): o mekanizma x64'ye ozgudur;
  hedef x86 (machine 0x14C) oldugu icin SEH fs:[0] frame-tabanli calisir
  ve manuel map'te zaten calisiyor

SORUN COZUMU
------------
- Sürücü yüklenmiyor: Test signing kontrolü (bcdedit /enum {current})
- DLL enjekte edilmiyor: Zula.exe korumalı ise kernel zorunlu
- CIHAZ ACILAMADI (2): \\.\zuladrv2 yerine \\.\GLOBALROOT\Device\zuladrv2
- NtLoadDriver 0xc00000022: BEDaisy hala calisir -> sc stop BEDaisy (Oncelikli)
- Menü görünmüyor: renderer DX9; hook yakalanamadiysa enjeksiyon zamanlamasina
  bak (test_inject "pencere durumu" satiri)
- Resolver hatalı: offset seti eski -> Note("[-] offset seti eski, yapisal cozum")
- nointegritychecks reddedilirse: kdmapper (mevcut akis: run_redeploy.bat)
- zula_starter.exe 0xc0000409 / offset 0x0000a50b ile OLUYOR: oyun
  klasorunde imzasiz dinput8.dll proxy'si varsa starter fail-fast olur
  (her deneme AYNI offsette; dosya launch sirasinda gelip gitse de
  crash degismez). COZUM: dinput8.dll -> dinput8.dll.bak (SILME, ad
  degistir; geri don olsun). Kanit: 13.12.2026 rename -> oyun acildi.
  Manifestte (zula_files2.xml) gecmedigi icin launcher onarimi bu dosyaya
  dokunmaz, her zaman yerinde kalir. Gamepad gerekirse .bak'i geri al
  (ama crash/blok mesaji geri gelir). NOT: rename SONRASI da WER'ye
  zula_starter 0xc0000409 kaydi dusebilir (starter hala ayni offsette
  oluyor) ama launcher devam ediyor ve oyun aciliyor - gorunur cokme
  yoksa onemli degildir (13.12.2026 olcumu: 2 acilis, ikisi de menude).
  Imzasiz DLL denetimi:
  Get-ChildItem C:\Zula\Game -Filter *.dll | ForEach-Object {
  [pscustomobject]@{F=$_.Name;S=(Get-AuthenticodeSignature
  $_.FullName).Status} } | Where-Object S -ne Valid

BILINEN RISKLER
---------------
- Zula.exe process adı farklıysa shared.h'deki ZULA_TARGET'ı düzelt.
- BattlEye nointegritychecks'i reddederse → attestation signing veya kdmapper'a geç.
- ENJEKSIYON ZAMANLAMASI (test edildi, kritik):
    ~4 modul  (process init)  -> enjeksiyon SURECI OLDURUR (DllMain bile calismaz)
    ~40 modul (d3d9 yok)      -> ENJEKSIYON PENCESI (CANLI TEST: 40 modulde
                                 enjeksiyon + tam DX9 zinciri guvenli, 60 sn+)
                                 d3d9 tam 43. modulde yuklenir (liste kaniti)
    43+ modul (d3d9 var)      -> hook kurulur ama Direct3DCreate9 cagrisi kacmis
                                 olabilir (oyun 43-45 araliginda cagiriyor)
  test_inject bu pencereyi otomatik bekler ("pencere durumu" satiri).
  loadLibrary ile DLL yukleme YASAK: 40 modulde LoadLibrary(d3d11) sureci
  olduruyor -> DLL yalnizca kernel MANUEL_MAP ile girer.

TANILAMA ARACLARI
------------------
- test_inject --auto         : GIZLI izleyici - oyunu bekle -> zamanli
                       enjeksiyon -> menu -> kapan (log: C:\zula\inject.log)
- inject_watch.ps1   : launcher -> yeni pid -> pencere(40 modul) -> enjeksiyon
                       -> 60 sn gozlem + crash olaylari
- test_inject --list <pid>    : PEB32'deki TUM modul adlari (IOCTL 0x808)
- test_inject --mod <ad> <pid>: tek modul sorgusu (why kodu + gezen adet)
- test_inject --pid <pid>     : mevcut surece enjeksiyon (pencere bekler)
- observe.ps1 / vtable_check.ps1 : launcher'siz gozlem / d3d9.h indeks sayimi
- NOT: LIST_MODULES/MOD icin sürücü 0x808 ile yeniden build + redeploy
  gerekir (run_redeploy.bat YONETICI ile; aksi halde sign "No certificates").
- "zula kapanmaya karar verdi" (acknexlog) BE kick'i DEGIL; process ici
  crash/hatadir. WER 0x00000000 + faulting module unknown = disaridan
  TerminateProcess (dump uretilmez).
- Manual map'te statik TLS kullanılıyorsa thread-local değişkenler bozuk olur
  (IMAGE_DIRECTORY_ENTRY_TLS loader tarafindan islencegi icin).
- zula.exe / zula_BE disaridan kapatilamaz (Erisim engellendi);
  taskkill / Stop-Process etkisiz - yeniden launcher ile acilmalidir.
- Reboot SONRASI her seferinde redeploy gerekir (driver duser + BEDaisy geri gelir).

FAZ 0-E NOTLARI (2026-12-16)
-----------------------------
- `loader.exe` VARSAYILAN olarak FAZ 0 durum makinesini calistirir:
  `zula - sithra` konsol basligi -> `\\.\zuladrv2` / GLOBALROOT kontrolu
  -> `driver not ready.` -> `game waiting.` (500 ms) -> `pid <pid>` ->
  `overlay.exe --pid <pid>` -> `attached. bas` -> konsolu simgeye indir.
  Oyun kapaninca `game closed. bas` -> `game waiting.`.
  Komutlar: `status`, `detach`, `quit`. `--console` konsolu ACIK tutar.
  Test kancalari: `--test-nodrv`, `--test-nogame`, `--test-gamepid <pid>`.
- Veri semasi (FAZ C): sabit `me` (EV+0x928) referans DEGIL; yerel kayit
  `viewAnchor+0x28..+0x30` kamera konumuna en yakin dugumdur. Konum onceligi
  `+0x68..+0x7C` (iki vektor adayi: 0x68 ve 0x74), sonra `+0xC8/+0xCC/+0xD0`,
  son care eski `+0x28`. Sinif bayti halkadaki baskin siniftan gelir
  (`// GECICI`); hp/team offsetleri `offsets.ini`den, yoksa ilgili cizim
  kapali. Dump/diff: `tools\dumpdiff.ps1`, `tools\fazc_diff.ps1`.
- Kamera birimi (FAZ E): varsayilan DERECE (`aci*1024` fixed-point,
  tilt ±92160). Ust uste 2 kare readback tutmazsa radyan (`aci*D2R*1024`)
  denenir. KESIN BIRIM, oyun acikken `C:\zula\overlay.log` icindeki
  `[aim] unit: ... TUTTU | derece ip=... | radyan ip=...` satirindan
  okunup buraya yazilir. Bu oturumda oyun kapali oldugu icin satir YOK;
  birim dogrulanmamis sayilir.
- Katman geometrisi (FAZ G/H): overlay her karede `GetClientRect(zula) +
  ClientToScreen(zula)` ile HEDEFIN ISTEMCI ALANINA oturur; `GetWindowRect`
  geometri icin kullanilmaz (pencereli modda disari tasar). Dikdortgen
  degisince `SetWindowPos(...,SWP_NOACTIVATE|SWP_SHOWWINDOW)`, degismeyince
  cagrim yok. Menü acikken `ClipCursor(istemci)`, her kare `SetCursor(NULL)`,
  `WM_SETCURSOR` TRUE, `WS_EX_TRANSPARENT` kaldirilir; DirectInput proxy
  (`C:\Zula\Game\dinput8.dll`) fare tus/eksenlerini sifirlar. Kapanista
  IDC_ARROW + `ClipCursor(NULL)` + TRANSPARENT geri. Arac:
  `tools\fazgh_state.ps1 -Toggle -Shot C:\zula\gh.png`. Oyun kapali oldugu
  icin G1-G7 calisma zamani kabulu GECEMEDIM; kod duzeyi G-KOD/H-KOD GECTI.
- Diger kabul kanitlari ve GECEMEDIM maddeleri: `docs\workorder.md` bolum 10.

Lisans
------
Acik kaynak degildir. Kullanim sadece kendi test ortaminiz icindir.

ENJEKSIYON ZAMANLAMA — KRITIK NOTLAR
-------------------------------------

### Erken enjeksiyon neden öldürüyor

Zula.exe başlar başlamaz (`modul < 40`) enjekte edilirse `cheat32.dll`
yüklendiğinde `d3d9.dll` henüz mevcut olduğu için `Direct3DCreate9` çağrısı
DLL_PROCESS_ATTACH'tan **önce** gerçekleşmiş demektir. Bu durumda DLL init
anında vtable boş ya da tanımsız pointer içerir ve hook girişimi 1–2 saniye
içinde süreci öldürür. Belirti: `hk_Present` hiç loglamamaz, `g_frameCount`
sıfırda kalır. Kanıt: `19 dk gecikmeli inject -> present 0`.

### Geç enjeksiyon neden gerekli

Doğru pencere: `modul >= 40 && d3d9.dll HENÜZ YOK`. Bu aralıkta
`Direct3DCreate9` henüz çağrılmamıştır; DLL yüklendikten sonra `d3d9.dll`
ilk kez `LoadLibrary` ile çekilir ve `cheat.cpp` bu çağrıyı hook'lar,
`CreateDevice` → `Reset`/`Present` zincirini ele geçirir.
`test_inject.exe` bu koşulu döngüyle bekler, koşul sağlanınca enjekte eder
ve kendiliğinden kapanır.

### dinput8.dll yerine koyma yolu neden reddedildi

`dinput8.dll`'i oyun klasörüne bırakmak (proxy DLL yöntemi) `shinput.cpp`'in
mevcut kullanım amacıdır — girdi **izolasyonu** için kullanılır, **enjeksiyon
vektörü** olarak değil. Sebep:

1. Oyun klasörüne yazma BEDEN EZGÜ / GameGuard dosya bütünlüğü taramasına girer.
2. `dinput8.dll` yükleme zamanı `d3d9.dll`'den önce gelir; bu yüzden D3D9
   vtable henüz geçerli değildir ve Present hook aynı erken enjeksiyon
   sorunuyla karşılaşır.
3. Mevcut `shinput.cpp` proxy'si yalnızca `GetDeviceState`/`GetDeviceData`'yı
   sıfırlar, `DllMain` üzerinden D3D hook yapmaz; mimarisel ayrım korunur.

Sonuç: D3D9 hook **her zaman** `cheat32.dll` üzerinden, kernel `MANUAL_MAP`
ile yapılır; `dinput8.dll` sadece girdi izolasyonu için kalır.
