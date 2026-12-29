# ACKNEX A8 statik analiz - anchor'lar (Asama 0 + Asama 1)

## GUNCEL OFSETLER (24.12.2026 - ofset.txt, acknex.dll 8.4.6.1 / SizeOfImage 0x00A4C000)

> Asagidaki tarihsel bolumlerdeki RVA'lar ESKI build'e aittir. Aktif kod ve bu
> bolum guncel `ofset.txt` degerlerini kullanir (VA = 0x10000000 + RVA):

| ad | RVA | not |
|---|---|---|
| EngineVarsBase | 0x251770 | ENGINE_VARS, 0xAF4 bayt |
| camera / DefaultCamera | 0x252088 | EV+0x918 |
| light_view | 0x25208C | EV+0x91C |
| render_view | 0x252090 | EV+0x920 |
| watched | 0x252094 | EV+0x924 |
| me / my | 0x252098 | EV+0x928 |
| you / your | 0x25209C | EV+0x92C |
| player | 0x252124 | EV+0x9B4 |
| level_ent | 0x252138 | EV+0x9C8 |
| matView | 0x252174 | EV+0xA04 |
| matViewInv | 0x252178 | EV+0xA08 |
| matProj | 0x25217C | EV+0xA0C |
| matWorld | 0x252180 | EV+0xA10 |
| matViewProj | 0x252184 | EV+0xA14 (pointer slotu) |
| matProjInv | 0x252188 | EV+0xA18 |
| pd3d | 0x252208 | EV+0xA98 |
| pd3ddev | 0x25220C | EV+0xA9C |
| hWnd | 0x252210 | EV+0xAA0 |
| FirstEntity | 0x273E80 | entity liste basi |
| EntityHeapMin / Max | 0x273E84 / 0x273E88 | arena sinir slotlari |
| ActiveView | 0x27FFB8 | aktif VIEW* global slotu (render sirasinda dolar, kare sonunda sifirlanir) |
| ProjectionMatrix | 0x27FAA8 | 4x4 projeksiyon matrisi |
| Viewport | 0x27FC54 | X, Y, Width, Height |
| CameraPosX/Y/Z | 0x27FC6C / 0x27FC70 / 0x27FC74 | float |
| D3DGraphicsManager | 0x26EC2C | D3DDeviceOffset = +0x208 |
| LevelNamePtr | 0x268DA4 | |
| LevelMarkPrimary/Secondary | 0x24712C / 0x247130 | |
| TraceHitDistance | 0x26D8AC | |
| EngineScriptContext | 0x2516DC | |
| EngineVarFlags | 0x2706E0 | |
| KeyStateArray | 0x26D600 | mouse_left/right/middle = 0x26D800/04/08 |

> `ActiveView` slotu kare sonunda sifirlandigi icin dogrudan okundugunda cogu
> zaman 0 gorunur. Kod `view_anchor()` ile sirasiyla ActiveView (0x27FFB8) ->
> render_view (0x252090) -> camera (0x252088) +4 next -> son gecerli VIEW
> (hdr>>24 == 0x16) cozer. Canli ornekte camera->next her zaman gecerli view
> objesini (3AAD8015) verdi.

## FAZ 0.7 - RVA TABANI CANLI DOGRULAMA (29.12.2026, salt okuma)

Kaynak: `_diag_rva_base.ps1` / `_diag_list.ps1` / `_diag_walk.ps1` / `_diag_ev.ps1`
/ `_diag_ptr.ps1` (surucu IOCTL 0x801 salt okuma, 0x803 GET_MODULE). Ortam: pid
29904, `acknex.dll` base=0x619D0000 size=0x00A4C000 (acknex_ver ile uyumlu).

| kontrol | beklenen | canli sonuc | karar |
|---|---|---|---|
| ent_next export RVA | 0xAE230 | `E9 5B A8 05 00` = jmp +0x5A85B -> RVA 0x108A90 | GECERLI |
| ent_next body | - | 0x108A90 prolog `8B 44 24 04 85 C0 75 06 A1 80 3E C4 61 C3` | GECERLI |
| FirstEntity slot | 0x273E80 | body `A1 80 3E C4 61` -> [base+0x273E80] (0x61C43E80) | GECERLI |
| next offset | +0x04 | body `8B 40 04` | GECERLI |
| arena min/max | 0x273E84/88 | body `39 05 84 3E C4 61` / `88 3E C4 61` | GECERLI |
| camera (EV+0x918) | 0x252088 | 0x00A3E2C8, hdr=0x16000001 (sinif 0x16 VIEW), +0x04 -> view zinciri | GECERLI |
| me (EV+0x928) | 0x252098 | 3 ardisik okuma: 0x1633E11C / 0x162DD4B0 / 0x5BFB92B0 | KARARSIZ - referans DEGIL |
| player (EV+0x9B4) | 0x252124 | 0x00000000 | BOS (mevcut kayitla uyumlu) |
| matView (EV+0xA04) | 0x252174 | 0x61C4FDD0, 16 float gecerli | GECERLI |
| matProj (EV+0xA0C) | 0x25217C | 0x61C4FAA8, 16 float gecerli | GECERLI |
| matViewProj (EV+0xA14) | 0x252184 | 0x61C4FD90, birlesik matris okundu | GECERLI |
| ActiveView slot | 0x27FFB8 | 0x00000000 (kare arasi sifirlanir - beklenen) | BEKLENEN |
| ent_scale export | YOK | exports.txt: yalniz ent_bonescale (ord 132) | DOGRULANDI |

**Sonuc:** GUNCEL OFSETLER tablosu (0x251770 / 0x252088 / 0x252098 / 0x273E80 /
0x273E84/88 / 0x27FFB8 / 0x252174 / 0x25217C / 0x252184) CANLI DOGRULANDI.
Asagidaki tarihsel bolumlerde gecen `0xE5E0` (ent_next), `0x265E6C` (liste basi),
`0x265E70/74` (arena), `0x243578` (EV), `0x243E90` (camera) degerleri ESKI
build'e aittir; KULLANILMAZ. Kamera dairesi `camera+0x1C` uzerinden view
zinciri FAZ 0.7'de de dogrulandi (0x16000001 hdr -> sinif 0x16).

Not: `me` (EV+0x928) gecerli bir entity'ye isaret eder (me+0x0C model adi
okunabildi, orn. `YG_ALP_HA_A.MDL`) ancak degeri kare bazinda degistigi icin
KONUM/TAKIM referansi olarak KULLANILAMAZ. Kamera dairesi icin `camera`
(EV+0x918) sabit ve guvenilir.

---

Tarih: 30.11.2026. Kaynak: `C:\zula\Game\acknex.dll` (acknex 8.4.6.1, "A8 Engine",
Gamestudio/Conitec, x86 / machine 0x14C / PE32), tam disasm `C:\zula\acknex_disasm.txt`
(VA = image base `10000000` + RVA), export'lar `C:\zula\acknex_exports.txt` (462 adet).

## Asama 0 - surum ve yuzey

- `dumpbin /headers`: 14C machine (x86), PE32, subsystem Windows GUI.
  -> WOW64 adaptasyonu ANA YOL (x64 degil).
- `dumpbin /imports C:\zula\Game\Zula.exe`: Zula.exe'nin acknex'ten import ettigi TEK
  isim `engine_open` (IAT `4360A8`). Zula.exe `.text` yalniz 0x7000 ve **Themida**
  korumali (`.themida` 0x3E8000). Yani oyunun tum motoru acknex.dll icinde.
- `dumpbin /exports acknex.dll` -> `C:\zula\acknex_exports.txt`. Anahtar export'lar:
  `ent_create 0xE680`, `ent_next 0xE5E0`, `vec_for_ent 0xA8E0`, `vec_to_screen 0xA840`,
  `vec_to_angle 0xAA90`, `vec_for_angle 0xAD40`, `proc_client 0xCD00`,
  `proc_local 0xCD20`, `client_find 0x12960`, `engine_open 0x4B310`,
  `engine_getvar 0x11C70`, `engine_frame 0x49C80`.
- Bolumler: `.text` VA 0x1000 / `.rdata` VA 0x1B0000 (RawPtr 0x1AF000) /
  `.data` VA 0x208000 / `.themida` VA 0x5F7000.

## Asama 1 - anchor'lar (hepsi ASLR'e dayanikli: acknex_base + RVA)

### 1) ENGINE_VARS (tum engine degiskenleri tek struct)

`engine_open` (RVA `0x4B310`) disasm'i:

```
1004B317: cmp  dword [10224C34],0        ; engine zaten acik mi
1004B320: mov  eax,10243578h             ; DONUS: ENGINE_VARS*
1004B33E: push 0AF4h / push 0 / push 10243578h / call memset
```

- **ENGINE_VARS = acknex_base + 0x243578, boyut 0xAF4 (2804 bayt), `.data` icinde STATIK.**
- Zula.exe bu donusu saklar; biz de `acknex_base + 0x243578` ile ayni yere gideriz.

### 2) Alan haritasi (avars.h yerine, 120 alan statik olarak cozuldu)

Var kayit fonksiyonu `1001BDF0` su kalibi cagiriyor:

```
push <ENGINE_VARS icindeki slot>   ; °isken
push <"ad" string VA>             ; .rdata
push esi / call 1001BDF0
```

Bu kalip taranarak ad -> offset eslemesi cikarildi (cikti `C:\zula\engine_vars.txt`,
script `dump_vars.ps1`). Onemli alanlar (EV+ = ENGINE_VARS icindeki offset):

| ad | EV+ | RVA | not |
|---|---|---|---|
| `camera` | 0x918 | 0x243E90 | kamera (pointer/handle - asagidaki not) |
| `light_view` | 0x91C | 0x243E94 | camera ile ikiz pointer |
| `render_view` | 0x920 | 0x243E98 | |
| `watched` | 0x924 | 0x243E9C | |
| `me` / `my` | 0x928 | 0x243EA0 | **BAGLAM DEGISKENI**: calisan script'in entity'si - motor her script baglaminda yeniden atar, kare bazinda degisir. **REFERANS DEGIL** (2026-12: macta saniyede onlarca farkli deger gozlemlendi) |
| `you` / `your` | 0x92C | 0x243EA4 | bakilan hedef |
| `player` | 0x9B4 | 0x243F2C | player entity - **macta bile hep 0** (2026-12: `ok=1 deger=0x0`) -> **REFERANS DEGIL** |
| `level_ent` | 0x9C8 | 0x243F40 | |
| `matEffect` | 0xA00 | 0x243F78 | 4'er bayt aralikli = MATRIX* (64 bayt'lik 4x4) |
| `matView` | 0xA04 | 0x243F7C | view matrisi pointer'i |
| `matViewInv` | 0xA08 | 0x243F80 | |
| `matProj` | 0xA0C | 0x243F84 | proj matrisi pointer'i |
| `matWorld` | 0xA10 | 0x243F88 | |
| `matViewProj` | 0xA14 | 0x243F8C | |
| `matProjInv` | 0xA18 | 0x243F90 | |
| `pd3d` | 0xA98 | 0x244010 | |
| `pd3ddev` | 0xA9C | 0x244014 | **IDirect3DDevice9*** |
| `hWnd` | 0xAA0 | 0x244018 | oyun penceresi |

### 3) Entity listesi (ENGINE_VARS DISINDA - ayri global)

`ent_next` (export 0xE5E0) bir thunk -> gercek govde `100695B0`:

```
ent_next(e):
  if (!e) return [acknex_base+0x265E6C]     ; LISTE BASI  (RVA 0x265E6C)
  n = *(uint32*)(e + 0x04)                   ; NEXT OFFSET = +0x04
  if (n <  [acknex_base+0x265E70]) return 0  ; arena min    (RVA 0x265E70)
  if (n >= [acknex_base+0x265E74]) return 0  ; arena max    (RVA 0x265E74)
  loop: d = *n & 0xFF000000
        if (d == 0x04000000 || d == 0x05000000) return n   ; entity sinifi
        n = *(uint32*)(n + 0x04); if (!n) return 0
```

- **liste basi: `acknex_base + 0x265E6C`**
- **next offset: `+0x04`**
- ilk dword'un ust bayti = sinif; ent_next 0x04 / 0x05'i entity kabul ediyor,
  digerlerini atliyor. (Sarmalayici karisik liste -> sinif/flags dogrulamasi zorunlu.)

### 4) camera / pan / tilt

- `camera` = `*(acknex_base + 0x243E90)` -> kamera objesi pointer'i.
  Kanit (`1003A2B0`): `push 0; push "camera"; call 10039730; mov [10243E90],eax`
  + `or dword[eax+1C],0C000h`.
- Objeye erisim ornekleri: `1007F2A8 mov edx,[edi+88h]` (kamera +0x88 alan),
  `1007F2D7 fld [eax+3DCh]/[+3E0h]/[+3E4h]` -> uc float (muhtemel x,y,z; obje
  `[10271B90]` uzerinden). **Bu offset'ler runtime'da dogrulanacak (Asama 2).**
- `vec_to_screen` (export 0xA840) -> `1007F430`: motorun kendi W2S'i; kamera
  matrislerini (`1007D880/1007D7A0/1007E7D0`) kendi kuruyor.

### 4b) VIEW objesi - sinif 0x16, boyut 0xF8 (Asama 2, statik kanit)

- Factory `10039730`: `push 0F8h / push 16000000h / push 16h` -> **sinif 0x16,
  boyut 0xF8**. `camera` EV objesi bu turden; `camera+0x3DC` YABANCI bellek
  (sahte veri) -> dump 0xF8'e kisitlandi.
- **VIEW alanlari (hepsi int, /1024 = birim):**
  - `+0x28/+0x2C/+0x30` = **x, y, z** (dunya birimi; kanit `1007D880`
    `fild [ecx+28..3C]` -> `*101B2DE8 = 1/1024` -> `10271DA8..DBC`).
  - `+0x34/+0x38/+0x3C` = **pan, tilt, roll** (kanit ayni; birim DERECE).
  - `+0x48` = **FOV** (int, /1024 = derece, ~94; `1007B3E0` -> `*101BBFB0 = PI/360`
    = yari-acI).
  - `+0x40/+0x44` = 0 -> +0.5 (ekran merkezi ofseti), `+0x4C` = 1024 -> 1.0.
  - `+0x14/+0x20` = viewport rect (sar 10), `+0x1C` = flag
    (yaratilista `or 0C000h`, test `0x410`).
- **Birim KARARI: A8'de pan/tilt DERECE** (onceki "radyan" kaydi YANLISTI):
  `1006E1A0` (Euler->matris) `*101B3A60 = 0.0174532923847437 = PI/180` + sin/cos.
  Yani uretici derece aliyor, radyana ceviriyor. Aimbot `atan2/asin` sonucunu
  **derece** olarak yazacak.
- **IKI TABLO AYRI KULLANILIR (2026-12):** Bu tablo VIEW (0x16) objelerine
  aittir. ENTITY struct'i FARKLIDIR: entity'de `+0x28..+0x30` **pozisyon
  degildir** (8704 node dump: x==y==z, |v|<=10 -> olcek/parametre).
  VIEW tablosunu entity'ye, entity tablosunu view'a **KARISTIRMA**
  (ENTITY tablosu bkm. 4g).

### 4c) Evrensel obje listesi + aktif view (Asama 2, statik kanit)

- **head = `acknex_base + 0x260000`, next = `+0x04`** (entity listesinden ayri).
  **CANLI KANIT (01.12.2026): listedeki tum node'lar sinif 0x16** (survey
  "10 node, 10 cls16" / "6 node, 6 cls16") -> **bu bir VIEW listesi; 0x16 = VIEW
  sinifi KESIN.** Baska sinifli nesne bu listede gorulmedi.
- **`[obj+0x1C] & 0x4000`** (kanit `100670E6/100670F6`:
  `test dword [esi+1Ch],4000h`). **YON KESINLESTI (`10068080` okundu):**
  `ecx` = kaynak (float), `edx` = hedef (int), `*101B0DE0` (=1024.0) ile
  donusum; cagri `ecx=10271DA8 (deri)`, `edx=[esi+28h]` ->
  **`deri` -> `nesne+0x28/+0x34` YAZAR** (float -> int, x1024).
  Yani 0x4000 tasiyan nesneler o fonksiyon calistiginda motor tarafindan
  **ustune yazilir**.
- **0x4000 GUVENILIR DEGIL (canli):** anchor her zaman tasmiyor
  (orn. anchor `fl=00000001` ile taramalar var) ve ayni nesne zamanla
  `24404041` -> `24400041` oluyor (bit kapaniyor). Ayrisc icin **`deri`
  eslesme testi** kullaniliyor: `deri fark max=0.0000 -> DERI ILE ESLESIYOR`
  (anchor ile birebir, iki farkli oturumda dogrulandi).
- `camera` EV **aktif render kamerasi DEGIL**: `camera` ve `light_view`
  **AYNI nesne** (orn. `0388EE48`), `+0x28..+0x3C` hepsi sifir, `render_view = 0`.
  Gercek kamera `deri` blogundan geliyor.

### 4d) KESIN ANCHOR: aktif view pointer globali (canli log kaniti, 01.12.2026)

`C:\zula\cheat.log` (pid 25592, base `64300000`, ana menu):

```
[acknex] aktif cam global [10271E6C] = 3B1781B1
[acknex] deri DAC..DC0: -471.502 44.327 88.896 | -3.170 0.000 718.500
[acknex] AKTIF VIEW 3B1781B1 hdr=16800003 fl=24404041
    /1024: 1464.849 -471.502 44.327 | 88.896 -3.170 0.000  FOV=60.000
[acknex] obje listesi: 12 node, 1 aktif view
```

- **`aktif view* = *(acknex_base + 0x271E6C)`**  (RVA 0x271E6C, `.data`)
- Ayni deger `deri DAC..DC0` bloğunda = `+28/+2C/+30 | +34/+38/+3C`
  (`x y z | pan tilt roll`) -> **deri bloğu bu objeden geliyor** (senkron).
- Dogrulama: `hdr` ust bayti **0x16** (VIEW sinifi). `fl & 0x4000` **her zaman
  set degil** (bkz. 4c) -> ana dogrulama `deri` eslesme testidir.
- Menude FOV 60.000 / onceki oturumda 93.994 -> FOV ayari duruma gore degisiyor,
  sabit degil.
- **Aimbot yazilacak obje = `*(base+0x271E6C)`, alan `+0x34` (pan) / `+0x38` (tilt),
  int /1024 = DERECE.** Menu'de kamera sabit; maçta fare ile `cam_dump`
  "cam degisim +034/+038" satiri kanit olacak.

### 4e) YAZMA ZINCIRI: deri blogunu kim besliyor (disasm, 01.12.2026)

Iki yazici var, yonleri farkli:

**(A) `1007D880(view*)` -> ANCHOR + DERI (nesne -> global)**
```
1007D880: mov ecx,[esp+8]           ; arguman = view*
1007D885: mov [10271E6C],ecx        ; ANCHOR GLOBAL = arguman
          fild [ecx+34h] * (1/1024) -> [10271DB4]   ; pan
          fild [ecx+38h] * (1/1024) -> [10271DB8]   ; tilt
          fild [ecx+3Ch] * (1/1024) -> [10271DBC]   ; roll
          fild [ecx+28h] * (1/1024) -> [10271DA8]   ; x
          fild [ecx+2Ch] * (1/1024) -> [10271DAC]   ; y
          fild [ecx+30h] * (1/1024) -> [10271DB0]   ; z
          fild [ecx+48h] * (1/1024) -> [10271D9C]   ; FOV
          fild [ecx+40h] * (1/1024) + 0.5 -> [10271DA0]
          fild [ecx+44h] * (1/1024) + ... -> [10271DA4]
          fild [ecx+4Ch] * (1/1024) -> [10271D94]   ; = 1.0
```
**deri blogu = `base + 0x271D94`, 12 float:**
`[+4C=1.0, ?, FOV(+48), 0.5(+40), 0.5(+44), x, y, z, pan, tilt, roll, ?]`
-> log'daki `deri D94..DC0` ile **birebir** (`deri fark max=0.0000`).

Cagrilari: `100114DA`, `10013353` (once deri'yi local'e kopyalar), `1007D986`,
`1007DEF5`, **`1007F3F2`**:
```
1007F3D1: mov esi,[esp+8] ; arguman
1007F3D7: jne ... ; yoksa
1007F3D9: mov esi,[10243E90]       ; CAMERA globali (base+0x243E90)
1007F3DF: cmp esi,[10271BC8]       ; son aktif view
1007F3E5: je  skip                 ; degismediyse cagirma
1007F3F2: call 1007D880            ; SetActiveView
```
Ikinci yazici `10080FA5`: `mov [10271E6C], eax` burada `eax = [10243E94]`
= **light_view** (epler `!= ebp` ise).

**(B) `100670E6` dongusu -> DERI'YI 0x4000 NESNELERINE YAZAR (global -> nesne)**
```
100670E6: mov esi,[10260000]       ; liste head (base+0x260000)
100670F1: mov edi,4000h
100670F6: test [esi+1Ch],edi       ; fl & 0x4000
100670F9: je  next
100670FB: lea edx,[esi+28h]        ; HEDEF = nesne x,y,z
100670FE: mov ecx,10271DA8h        ; KAYNAK = deri
10067103: call 10068080            ; float*1024 -> int
10067108: lea edx,[esi+34h]        ; HEDEF = nesne pan,tilt,roll
1006710B: mov ecx,10271DB4h
10067110: call 10068080
10067115: mov esi,[esi+4]          ; next
```
`10068080`: `ecx`=kaynak float, `edx`=hedef int, `*101B0DE0` (=1024.0),
`call 10173E50` (float->int) -> **yon kesin: deri -> nesne.**

**(C) deri'nin ASIL kaynagi (canli test, 22:44):**
- `kaynak 2660FC: 0.000 0.000 0.000 | deri xyz fark max=1657.5703 -> eslesmiyor`
  -> `102660FC..104` **aktif degil**.
- `dizi 264748: blk=187D5D08 count=0 arr=00000000` -> `count=0`, dizi yolu
  (`100670AF`) da **atlandi** (`jle 100670E5`).
- `deri fark max=0.0000 -> DERI ILE ESLESIYOR` (anchor ile).
-> **Kalan tek yazici (A): `deri <- anchor`.** Yani anchor'un `+0x28..+0x4C`
alanlari gercek kaynaktir; **yazma hedefi anchor view'dir**.

### 4f) `+0x04` = liste sirasi, PARENT/CHILD DEGIL (kanit)

`camera -> +0x04` zinciri ile survey sirasi karsilastirildi:
```
0x16[3] 0388EE48 <=CAMERA   (fl=00008000, pos 0,0,0)
0x16[4] 783C6C90            (fl=21402041, pos -500,1400,100)
0x16[5] 3AF381B1 <=ANCHOR   (fl=24404041, pos 4842.6,24.3,-17.4)
zincir cam->anchor: EVET (halka 2)
```
Zincir halkalari birebir survey indisleri -> **`+0x04` sadece listeyi tasir.**
- `OWNER(candidate)` = "anchor'un listedeki oncesi" demektir; bazi taramalarda
  `camera EV`, bazilarinda farkli nesne, bazilarinda **yok** (anchor listenin
  basindaysa). **Yazma hedefi olarak kullanilamaz.**
- `camera+0x04` her zaman anchor'u gostermez (halka 1 de olabilir, 2 de).

### 5) Diger yararli export'lar

- `proc_local(a,b)` -> `10062BA0` mod 2 ; `proc_client(a,b)` -> ayni fonksiyon mod 0.
- `client_find` 0x12960, `engine_getvar(name)` 0x11C70 -> `1001D110` ad lookup'i,
  donus: tanimlayici; `+8` = tip. **offset'i bilmeden ad ile de erisilebilir.**

### 4g) ASAMA 2'NIN GERCEK LISTESI: ENTITY ring'i (VIEW listesi DEGIL)

**Sorun:** `base+0x260000` listesi survey'de **%100 VIEW** cikti (10/10, 6/6
node cls=0x16). VIEW sadece kamera: poz, acI, arc. **VIEW'de health/type/skill
YOK.** ESP'in ihtiyaci ENTITY listesi: **ayri ring, ayri sinif bayti.**

**ENTITY tablosu (2026-12 durumu; VIEW tablosu ile KARISTIRILMAZ):**

| alan | offset | durum |
|---|---|---|
| sinif bayti | `+0x00` ilk dword >> 24 | **DOGRULANDI** (ent_next 0x04/0x05'i entity kabul ediyor) |
| next | `+0x04` | **DOGRULANDI** |
| arena min/max | `base+0x265E70` / `+0x265E74` | **DOGRULANDI** |
| flags adayi | `+0x1C` | gozlemlendi (dump `fl=`), anlam asamasinda |
| x, y, z | **BILINMIYOR** | **diferansiyel aranacak** (Asama 2): oncelik `+0x68..+0x7C` (6 bitisik sutun, +-843k, 286-309 farkli deger -> iki vektor gibi), sonra `+0xC8/+0xCC` |
| `+0x28..+0x30` | - | **POZISYON DEGIL**: 8704/8704 node'da x==y==z, |v|<=10 (olcek/parametre; VIEW'da ise pozisyon) |
| type | **BILINMIYOR** | Asama 3: oyuncu/prop ayrimi (oyuncuda sabit kucuk tamsayi) |
| health | **BILINMIYOR** | Asama 3: hp > 0 ikinci filtre |
| ceset bayragi | **BILINMIYOR** | Asama 3: ayni geciste |

Not: `me`/`player` **referans degil** (bkz. EV tablosu notlari). Sinif su an
ring'in **baskin sinifi** ile (GECICI); kalici ayrim type/flags ile olacak.
Ayni anda 512 node'un buyuk kismi ayni sinif cikiyor (same=511) -> sinif
filtresi tek basina yetersiz, **Asama 3 zorunludur**.

**Yol (player globali dolunca):**
1. `player = *(base + 0x243F2C)` -> elde ayni anda **sinif bayti** ve **ring cipasi**.
2. `+0x00/+0x04` link alanlari VIEW'larda oldugu gibi -> `player`'dan `+0x04`
   yuruyerek ring'i dolas, `player`'a donunce dur (guvenlik: max 64 halka).
3. Ring'deki her node'un **sinif baytini player'inkiyle karsilastir**;
   eslesmeyenleri at -> prop / isik / decal gurultusu kendiliginden elenir.
4. Kabul: >= 8 entity'de tam 2 farkli deger alan slot = **TAKIM** (skill[]);
   yerel oyuncunun degeri hangi taraftaysa o **dost**.

**KURAL: `player=00000000` iken bu adim YAZILMAZ** - menu'de henuz mac yok,
bosa calisir. Maca girince player dolar, o zaman yazilir.

### 4h) ASAMA 4 ONCESI: yazma testi (B yazicisi nedeniyle duzeltilmis)

Iki yazici var, yonleri farkli (bkz. 4e):
- **A** `1007D880`: nesne -> deri (anchor int /1024 -> deri float)
- **B** `100670E6`: deri -> nesne (deri float x1024 -> nesne int, `fl & 0x4000`)

**B varsa nesneye yazip birakmak yetmez**: B `+28..+3C`'yi deri'den geri
basar, deger 1-2 karede eski haline doner ve "tutmuyor" sanilir.
**Birimler karisik:** deri **FLOAT**, nesne **INT** fixed-point. Karistirma.

**PROSEDUR (sira):**
1. Nesneye `+0x34` / `+0x38`'e **int** yaz: `(int)(derece * 1024.0f)`;
   tilt'i **+-92160** (`+-90 * 1024`) icinde clamp'le, pan 0..368640 wrap.
2. **5 kare boyunca geri oku**, her kare degerini `cheat.log`'a yaz.
3. Deger 1-2 karede donuyorsa -> **B'den once davranmak gerek**: A'nin
   cagiricisini hook'la ve yaziyi **A'dan hemen sonra** yap (**Present'te degil**).
4. Hala donuyorsa kaynak oyunun kendi input kodu -> **ayni karede fare
   deltasini sifirla**.
5. `deri`'ye yazma ancak 1-3 basarisiz olursa; deri muhtemelen kare ici
   gecici, kalici degil.

**B ile ilgili olcumum (canli, 22:44):** B'nin bulundugu fonksiyonun karede
calistigi kaniti YOK - `kaynak 2660FC = 0.000 0.000 0.000` (deri ile
eslesmiyor) ve `dizi 264748 count=0` (dizi yolu `jle` ile atlandi). Yani su
an deri'yi A besliyor gorunuyor. Test yine de **5 kare geri okuma** ile
yapilir; sonuc bunu ya dogrular ya da tekzip eder - tahmin yok.

### 4i) DIS MIMARI KALDIRILDI (kuruldu 02.12, silindi 04.12.2026)

**DURUM (04.12.2026):** `overlay.exe` (external ayri surec) ve `loader.exe`
TAMAMEN SILINDI - kullanici karari: tek giris, hicbir yardimci pencere/
konsol YOK. Tek akis: `test_inject.exe --auto` (gizli bekleme) -> kernel
MANUEL_MAP -> `cheat32.dll` -> **menu oyunun icinde OTOMATIK acilir**
(kanit 04.12.2026: `modul=40, d3d9 YOK` penceresinde inject ->
`device .text hook Reset/Present` -> `ImGui hazir` -> `menu otomatik
acildi`; `C:\zula\inject.log` = `BASARILI (hata=0)`; injector basariyla
kendi kendine kapandi, gorunur pencere 0).
Asagidaki bolum tarihsel kanittir; IOCTL/zamanlama/UAC bulgulari GECERLI.

Eski mimari (02.12.2026): surucu IOCTL + ayri surec overlay.exe.

Oyuna DLL GIRMEZ. Okuma/yazma `IOCTL_ZULA_READ_MEMORY` (0x801) /
`WRITE_MEMORY` (0x802), modul `GET_MODULE` (0x803) uzerinden. Sürücü
`rw_copy` = `MmCopyVirtualMemory(PsGetCurrentProcess(), local, proc, remote, ...)`
-> **baglam gerektirmez, dis surecten calisir** (kanit: overlay.exe
`--pid` ile baglandi).

**Canli kanit (02.12.2026):**
- `GET_MODULE acknex.dll` dis surecten: `base=61520000` / `60CE0000`
  (A8 `SizeOfImage=A43000` ile uyumlu) - PEB32 yuruyusu calisiyor.
- `\\.\zuladrv2` acilmazsa `\\.\GLOBALROOT\Device\zuladrv2` fallback'i
  kdmapper map'lenmis surecte de calisiyor (elevated olmadan bile).
- **Zamanlama penceresi (kritik):** enjeksiyon `modul >= 40 && d3d9.dll HENUZ YOK`
  iken yapilmalidir. `d3d9` yuklendikten sonra `Direct3DCreate9` cagrisi
  gectigi icin internal zincirde `present` sayaci 0 kalir (02.12.2026
  olcumu: 19 dk gecikmeli inject -> present 0; modul=40'da inject ->
  `present 120/240/360` + `[hotkey] INSERT thread aktif` + `ImGui hazir`).
- **loader.exe KALDIRILDI (02.12.2026):** konsol penceresi "program gibi
  duruyordu". Launcher akisi (kisayol .lnk -> Uninstall InstallLocation ->
  `*launcher*.exe`; `game_up_ext` = acknex GET_MODULE + pencere + BEService;
  `wait_game_ext` 10 dk / END iptal) `overlay.exe --auto` icine tasinildi,
  **simdi o da silindi**: bekleme + zamanli enjeksiyon `test_inject.exe
  --auto` icinde (inject.log'a yazar, ENJEKSIYONDAN SONRA KENDI KENDINE
  KAPANIR; oyun kapanirsa izleyici yeni oyunu bekler, iptal END).
  `--auto` konsolu `SW_HIDE` ile acar (ConsoleWindowClass gorunmez).
- **UAC (02.12.2026 olcumu):** `zula_launcher.exe` manifesti
  `requireAdministrator` -> `ShellExecuteEx(open)` **1223
  ERROR_CANCELLED** dondurur (UAC onayi verilmezse, ~2 dk sonra iptal).
  `runas` ile tekrar denenir; onay "Evet" -> launcher acilir. Overlay'in
  kendisi elevated DEGIL (GLOBALROOT fallback'i yeter); tek UAC, launcher.
  Dogrulama: `--auto` logda `[+] Zula zaten acik, launcher atlandi (pid 9404)`
  + `[fare] menu acildi`, gorunur pencereler `zula_overlay` (konsol YOK).
- Internal'da `taskkill /IM zula.exe` BE tarafindan **Erisim engellendi**
  -> pencereye `WM_CLOSE` + `SC_CLOSE` (close_game.ps1) ile kapanir.

**INSERT (iki zincirde de ayni cozum):** `WM_KEYDOWN` yalnizca odakli
pencereye gider (konsol/launcher ondeyken oyun gormez) -> hotkey thread
`GetAsyncKeyState` ile global yakalar; `g_open` volatile, istek `g_toggle`
uzerinden render thread'ine gecilir (user32 hook'lari tek thread'de).
`feed_input()` ile girdi odaktan bagimsiz beslenir (`ScreenToClient` sart);
menu acikken `WM_INPUT/WM_MOUSEMOVE/LBUTTONDOWN/UP/RBUTTONDOWN/UP` yutulur.

## Teknik kurallar (kod yazarken)

- lite-C struct **alignment = 1 byte** -> header ile derleceksek `/Zp1`.
- `var` = 4 byte (int/float ayni); VIEW objesinde pan/tilt/roll/FOV **int, /1024 = DERECE**.
- tum adresler `acknex_base + RVA` (ASLR); `acknex_base` zaten `mod_base32("acknex.dll")`.
- `me` (EV+0x928) kendi oyuncunun ptr'i; kamera pozisyonuna 30 birimden yakin entity
  kendini elemer (Asama 2 kurali).
- Cizim kodu **Asama 3'e kadar YOK**; once Asama 2'de her entity'nin
  addr/type/flags/health/skill degerleri `C:\zula\cheat.log`'a yazilacak, tahmin yok.

## Dosyalar

- `C:\zula\acknex_disasm.txt` - tam disasm (117 MB)
- `C:\zula\acknex_exports.txt` - 462 export + RVA
- `C:\zula\zula_imports.txt` - Zula.exe importlari (tek: engine_open)
- `C:\zula\engine_vars.txt` - 120 alanlik ad -> EV+ offset haritasi
- `C:\zula\camera_offsets.txt` - kamera uzerinden fld/fstp offset listesi (14 satir)
- `dump_vars.ps1` - haritayi ureten script (repo icinde)
- `dump_cam.ps1` - kamera offset'lerini ureten script (repo icinde)
- `C:\zula\cheat.log` - Asama 2 canli kanit (entity addr/type/flags/health/skill,
  AKTIF VIEW satirlari, kamera degisim log'u)

---

## Asama 3 — ENTITY Struct (VIEW'dan ayrı tablo, 2026-12)

> **UYARI:** `+0x28/+0x2C/+0x30` **ENTITY'de pozisyon DEĞİLDİR** (8704 node
> dump: x==y==z, |v|<=10 → ölçek/parametre). Aynı offsetler VIEW'da pozisyon
> anlamına gelir. İki tabloyu karıştırma.

### ENTITY struct alanları (doğrulanmış)

| alan | offset | durum | kaynak |
|---|---|---|---|
| sınıf baytı | `hdr >> 24` (`hdr = *(u32*)node`) | **DOĞRULANDI** | `ent_next` 0x04/0x05 kabul |
| next | `+0x04` | **DOĞRULANDI** | `ent_next` gövdesi |
| flags adayı | `+0x1C` | gözlemlendi | dump `fl=` değerleri |
| pozisyon (öncelik 1) | `+0x68 / +0x6C / +0x70` | **aday** (esp.cpp `pos_try`) | 6 bitişik sütun; ±843k, 286-309 farklı değer |
| pozisyon (öncelik 2) | `+0x74 / +0x78 / +0x7C` | **aday** | aynı blok, ikinci vektör |
| pozisyon (öncelik 3) | `+0xC8 / +0xCC / +0xD0` | **aday** | esp.cpp |
| hp adayı | `+0x74` (int32) | **güçlü aday** | 15 oyuncuda tam 200; prop'larda 0 |
| hp adayı (yedek) | `+0x24` (int32) | zayıf aday | esp.cpp otomatik keşif |
| `+0x64` | pointer hedefi | araştırılıyor | `[pp]` log satırları |
| type | **bilinmiyor** | Asama 3 diferansiyel | oyuncu/prop ayırımı |
| team | **bilinmiyor** | Asama 3 diferansiyel | taraflar |
| ölü/ceset bayrağı | **bilinmiyor** | Asama 3 | flags içi bit |

### Diferansiyel yöntem (tip/hp/team için)

Diferansiyel, aynı anda oynanabilir oyuncu sayısının az olduğu bilgisinden
yararlanır (tipik: 10–16 oyuncu, yüzlerce prop/dekor node'u).

**Adımlar:**

1. `esp_dump.on` dosyasını oluştur → `esp.cpp` her 10 saniyede bir
   `esp_dump.txt`'e tüm node'ların `+0x00..+0xFF` bloğunu yazar.
2. **Statik dur:** Harita başındayken (kimse hareket etmez) iki dump al.
   Sabit kalan sütunlar → kimlik/bayrak alanları (tip, team, ölü bayrağı adayları).
3. **Yürü:** Kameraya en yakın node `g_local` ile doğrula. Pozisyon vektörü
   kamera ile korelasyon göstermeli: `|Δdump[k] - Δkamera| < eşik`.
4. **Sağa zıpla:** `g_local` bloğunda `+0x10..+0x1C` aralığındaki en yüksek
   değişen sütun → pozisyon (esp.cpp'nin `s_posOff = 0x10` kararı bu yoldan çıktı).
5. **type ayırımı:** 10 node'da `+0x00..+0x100`, 4 bayt adım; oyuncuları
   prop'lardan ayıran sabit küçük tamsayı → `type` offset.
6. **hp doğrulama:** Oyuncu node'larında `+0x74` = 200 (tam can); ölürken
   düşen değer → hp offset kesinleşir. `offsets.ini`'ye `hp=74` yaz.
7. **team:** Oyuncu bloğunda iki takım arası sabit fark → `team` offset.
   `offsets.ini`'ye `team=<offset>` yaz.
8. **Ceset bayrağı:** `hp==0` anında `+0x1C` veya başka flags sütunundaki bit
   değişimi → ölü filtresi.

### arena sınırları

```
min = *(u32*)(base + 0x265E70)
max = *(u32*)(base + 0x265E74)
```

`min <= node_ptr < max` koşulu dışındaki pointer'lar geçersiz; `ent_next`
bunları zaten reddeder, `walk()` da ek kontrol olarak kullanır.

## FAZ 0.8 - SURUM ANAHTARI + READ-ONLY KARARI (29.12.2026)

- Yeni anahtar: acknexVer=<acknex.dll dosya boyutu>_<ilk 8 bayt CRC32>.
  Disk degeri: C:\zula\Game\acknex.dll boyut 0x006B5A30 (7035440),
  ilk 8 bayt 4D 5A 90 00 03 00 00 00, CRC32 0x5FCC0701 =>
  acknexVer=006B5A30_5FCC0701 (offsets.ini ve C:\zula\offsets.ini).
- Uyusmazlik/eksik anahtar: read-only mod. ESP calisir; 0x4000 bayrak
  yazimi kapali; cheat.log'a 'ver mismatch' yazilir (olumcul degil).
- ent_next A=base+0xAE230 (jmp -> base+0x108A90) / B=base+0xE5E0
  siniflamasi, FirstEntity base+0x273E80 (+0x04 next, arena
  +0x273E84/+0x273E88, sinif 0x04/0x05, model +0x0C) FAZ 0.7'de
  canli dogrulandi; fallback .text taramasi 8B 41 04 ... C3.
- Entity offsets (kanit: eski loglar/dump): model=+0x0C, pos=+0x10
  (int/1024 x3), flags=+0x34 (log: flags=0x200). hpOff/teamOff/
  deadOff KANITSIZ -> offsets.ini'de bos; hp icin 'hp yok' + S3/S4,
  takim icin 'team unresolved' (filtre kapali, gri), olum S3/S4.
- Olculemeyenler (canli ortam yok): 20 karelik kill HP dump, 3 takim +
  3 dusman team diff, gercek kemik/vertex kapisi, FAZ 8 T1-T4 +
  tarama kaniti, FAZ 11 K17-K27, olcekli entity vec_for_ent
  karsilastirmasi. Bunlar raporda GECEMEDIM + sebep olarak kalir.

