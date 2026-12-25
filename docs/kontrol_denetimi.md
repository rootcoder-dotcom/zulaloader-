# Zula Kontrol Denetimi - A1..A6 Aimbot (Bellek Yazimi)

Tarih: 2026-12-25
Durum: Kod tamamlandi, `cmd /c build.bat` -> 0 hata (yalniz bilinen LNK4086 girisi uyarisi).
Canli enjeksiyon/test: kullanici `inject et` demeden YAPILMADI.

## Kapsam ve guvenlik

- Aimbot `src/esp_e15.cpp` icinde, `hk_Present9` -> `esp_e15_frame()` icinden calisir.
- Girdi enjeksiyonu YOK: `SendInput` / `mouse_event` yok; yalnizca okuma icin `GetAsyncKeyState`.
- Bellek yazimi yalnizca 2 int32: `view+0x34` (pan) ve `view+0x38` (tilt), 16.16 sabit nokta.
- Baska hicbir oyun alani aim tarafindan yazilmaz. `src/cheat.cpp` (KORU) degistirilmedi.
- Var olan ESP projeksiyonu, aday suzgeci ve bayrak yazma mantigi degistirilmedi.
- `src/esp_e15.cpp` icindeki tum erisimler `__try/__except` ve `lread/lread32` ile korunur.

## A1 - Hedef secimi

- Aday kumesi ESP ile ayni: `g_aday[]` (`CHAR_*MESH*.MDL`, self ve sifir konum haric).
- Mesafe: hedef noktasina 5 birim .. `aimMaxDist * 100` birim (varsayilan 200 m).
- FOV: `aimFovPx` (20..400 px, varsayilan 120) piksel yaricapindan aci esigine cevrilir:
  `theta = atan(radiusPx / focalPx)`, `focalPx = P[5] * viewportY * 0.5`.
- Aci farki: hedef yonu ile mevcut `matView` ileri sutunu (`V[2],V[6],V[10]`) arasindaki derece.
- Secim: en kucuk aci farki. Kilit tus basiliyken korunur; hedef adayliktan cikarsa
  (olum/despawn, sifir konum), FOV disina cikarsa veya mesafe asilirsa degisir.
- Kanit: `A1 aday=.. hedef=0x.. aci=..`

## A2 - Aci hesabi

- `dir = hedef_nokta - cam`, normalize. Motor duzeni raw = `(X, Z_horiz, Y_up)`.
- `pan = atan2(dir.y, dir.x)`; `tilt = -asin(dir.z)`.
- 16.16: `*65536`, `int32` (yuvarlanir); pan `[-pi, pi]`, tilt `[-1.45, 1.45]` rad.
- Nisan noktasi: kafa = `pos`, gogus = `pos - 60 birim` (dikey/asagi), en yakin = kafa/gogus
  arasindan nisangaha en yakin olan.
- Kanit: `A2 hedef_nokta=(..) pan=.. tilt=.. sar=.. kenet=..` (+ `p16/t16` ilave).

## A3 - Yumusatma ve insansilastirma

- Yumusatma 0 = aninda, 100 = en yavas (`factor = 1 - smooth/100`, alt sinir 0.02).
- Olu bolge: her iki eksen farki da 6 ham 16.16 birimden kucukse yazilmaz.
- Titreme: her yazima varsayilan `aimShake=2` icin +/-1.5 ham birim rastgele eklenir
  (ayar 0..10 arasi olcegi degistirir).
- Rastgele atlama: %8 olasilikla kare atlanir.
- Hiz egrisi: ilk 3 aktif karede step %60, sonra tam.
- Kanit: `A3 yum=.. olubolge=6 titreme=1.5 atlama=8 egri=ok`

## A4 - Isaret dogrulama (tek sefer)

- Kilitli hedefte aci hatasi (matView ileri yonu ile hedef yonu arasindaki derece) 10 kare olculur.
- Aday isaret ciftleri sirayla denenir: `(+1,+1)`, `(-1,+1)`, `(+1,-1)`, `(-1,-1)`.
- Hata art arda 3 kare artarsa cift erken reddedilir; 10 kare sonunda `hata_sonra < 1.5`
  ve hic 3 karelik artis yoksa cift sabitlenir.
- Kalibrasyon sirasinda yanlis isaret hedefi FOV disina itebilse bile olcumun tamamlanmasi
  icin kilitli hedef pointer'i korunur; kabulden sonra normal FOV/mesafe kilit kurali gecerlidir.
- Kanit: `A4 hata_once=.. hata_sonra=.. isaret=(pan,tilt)`

## A5 - Emniyet

- Menu acikken (`g_open`) aim tamamen bloklanir; yazim yapilmaz.
- Gecerli hedef yoksa (pozisyon sentinel/sifir, mesafe disi, FOV disi) yazim yoktur.
- Tus birakilinca hic yazim yapilmaz; kamera oldugu yerde kalir, geri cekilmez.
- FOV cemberi ve aim onizleme yalnizca aim girisi aktifken (tus basili / toggle acik ve
  menu kapali) cizilir; `cfg.aim` acik olsa bile bos durumda cizilmez.
- Kanit: `A5 menu=blok gecersiz=blok birak=yerinde fov=basili`

## A6 - Ayarlar ve kalicilik

- Varsayilanlar: ana anahtar kapali (`aim=0`), tus modu basili tut (`0`), tus RMB,
  nisan noktasi kafa (`0`), FOV 20..400 px (120), yumusatma 0..100 (35),
  maks mesafe 50..500 m (200), titreme 0..10 (2), hiz egrisi acik.
- Mevcut `C:\zula\ui_cfg.ini` yukle/kaydet ile kalicidir (AIM alanlari hazir).
- Kanit: `A6 anahtar=.. tus=.. fov=.. yum=..`

## Bekleyen canli dogrulama

Kullanici enjeksiyon istediginde:
1. `build\test_inject.exe --pid <oyun_pid>` (yuksek yetki) ile enjekte et.
2. `C:\zula\overlay.log` icinde A1/A2/A3/A4/A5/A6 kanit satirlarini dogrula.
3. Aim anahtarini ac, RMB basili tut ve A4 satirinda `hata_sonra < 1.5` ile
   art arda 3 kare artis olmadigini dogrula.
4. UI denetiminde `E kontrol=.. etkili=.. etkisiz=0 silinen=..` satirini dogrula.

Bilinen sinirlar:
- Canli test yapilmadi; gercek oyunda pan/tilt isaret cifti A4 tarafindan secilecek.
- Can/olum alani offseti (HP) onceki gorevlerde dogrulanamadi; hedef olumu/pratikte
  adayliktan cikma ve sifir konum uzerinden algilanir.
- Recoil/spread/silah/skin gercek motor etkileri hala kapsam disi (offset/uygulama yok).
- Isaret kalibrasyonu surec omru boyunca tek seferdir (DLL yeniden enjekte edilirse yeniden olculur).
