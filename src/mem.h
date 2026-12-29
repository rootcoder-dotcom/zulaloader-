#pragma once
/* mem.cpp - IOCTL okuma/yazma katmani (FAZ 4) */
#include <cstdint>
#include <cstddef>

bool     mem_open();                    /* surucu handle (overlay kendi acar, 3c) */
void     mem_close();
bool     mem_ready();

/* GET_MODULE (17): bulamazsa 0 -> status'a yazilir */
uint64_t mem_module(uint64_t pid, const wchar_t* name);

/* READ/WRITE (16): hata -> false / 0 (sürücü dogrular, çökme YOK) */
bool     mem_read(uint64_t pid, uint64_t addr, void* buf, size_t n);
bool     mem_write(uint64_t pid, uint64_t addr, const void* buf, size_t n);
uint32_t mem_read32(uint64_t pid, uint64_t addr, bool* ok);
bool     mem_read_float(uint64_t pid, uint64_t addr, float* value, bool* ok);
bool     mem_write32(uint64_t pid, uint64_t addr, uint32_t value, bool* ok);

/* IOCTL read sayaci (fps maliyet kaniti): mem_read basinda artar */
uint32_t mem_reads(void);

/* ---- Off: resolve sonucu (18) ---- */
struct Zoff {
    uint64_t base;         /* acknex.dll */
    uint64_t engineVars;   /* base + 0x251770 */
    uint64_t camera;       /* EV+0x918 degeri (pointer) */
    uint64_t me;           /* EV+0x928 */
    uint64_t player;       /* EV+0x9B4 */
    uint64_t matView;      /* EV+0xA04 */
    uint64_t matProj;      /* EV+0xA0C */
    uint64_t viewAnchor;   /* *(base+0x27FFB8) - aktif view (FAZ 6) */
    int      fields;       /* basarili okunan alan sayisi (0..5) */
    bool     verOk;        /* acknexVer uyumlu; false = read-only mod */
    bool     ok;           /* resolve tamam (verOk false olsa da okunur) */
};
extern Zoff g_off;

/* resolve (18): ENGINE_VARS alanlarini oku, acknexVer ile karsilastir.
   false = modul yok / okuma tamamen basarisiz. ver uyusmazligi olumcul
   degil: verOk=false => read-only (ESP okur, bayrak yazilmaz). */
bool off_resolve(uint64_t pid);

/* resolve'u sessizce tazele (5 sn'de bir): me/player/anchor sonradan
   dolabilir (mac basinda/sonunda). Sadece DEGER DEGISTIGINDE loglar. */
void off_refresh(uint64_t pid);

/* halkaya entity sayisi yaz (FAZ 5) */
void ctl_entities(int n);

/* menu istegi: ZF_REQ_MENU bitini okuyup temizler (tek seferlik).
   INSERT oyun odaliyken enjekte girdi BE tarafindan yutulabilir -
   halka bu durumda alternatif kanal. */
bool ctl_take_menu(void);

/* UI istekleri (Sistem sayfasi butonlari): ZF_REQ_RESCAN / ZF_REQ_EJECT
   bitlerini yazar; overlay dongusu ctl_take_req(mask) ile tuketir. */
void     ctl_req_rescan(void);
void     ctl_req_eject(void);
uint32_t ctl_take_req(uint32_t mask);
