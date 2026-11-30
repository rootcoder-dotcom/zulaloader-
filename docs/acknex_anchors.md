# ACKNEX A8 statik analiz - anchor'lar (Asama 0 + Asama 1)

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
| `me` / `my` | 0x928 | 0x243EA0 | **YEREL OYUNCU ptr** (self-elleme buradan) |
| `you` / `your` | 0x92C | 0x243EA4 | bakilan hedef |
| `player` | 0x9B4 | 0x243F2C | player entity |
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
- **Birim: A8'de pan/tilt RADYAN** (A6/A7'de derece). `vec_to_angle` (0xAA90) /
  `vec_for_angle` (0xAD40) export'lari ayni birimde calisir.

### 5) Diger yararli export'lar

- `proc_local(a,b)` -> `10062BA0` mod 2 ; `proc_client(a,b)` -> ayni fonksiyon mod 0.
- `client_find` 0x12960, `engine_getvar(name)` 0x11C70 -> `1001D110` ad lookup'i,
  donus: tanimlayici; `+8` = tip. **offset'i bilmeden ad ile de erisilebilir.**

## Teknik kurallar (kod yazarken)

- lite-C struct **alignment = 1 byte** -> header ile derleceksek `/Zp1`.
- `var` = 4 byte (int/float ayni), A8 pan/tilt **radyan**.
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
- `dump_vars.ps1` - haritayi ureten script (repo icinde)
