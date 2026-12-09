#pragma once
/* ZULA UI Tasarim Sistemi v1 - paylasilan durum + tokenlar.
   Tum yorumlar ASCII-only (c/g/i/o/s/u). */

#include <Windows.h>
#include <string>
#include <vector>
#include <initializer_list>
#include <cstdint>
#include "imgui.h"

/* ================= cheat.cpp'den tasinan veri ================= */
/* 1 sinif / 5 alan / 1 liste (spec) */
struct Offs {
    uintptr_t speed = 0, recoil = 0, ammo = 0, team = 0, health = 0, list = 0;
    void* cls = nullptr;        /* cozulen tek aday */
    void* listField = nullptr;  /* liste alaninin field objesi (static okuma) */
    bool fromIni = false;
};

struct Cfg {
    /* --- mevcut anahtarlar (config kaydet/yukle bunlari korur) --- */
    bool esp = false, teamOnly = false, aim = false, noRecoil = false, ammo = false, speed = false;
    int key = VK_RBUTTON;
    float fov = 8.f, speedVal = 2.5f;

    /* --- Gorsel modulu (Asem 3 cizim baglaninca etkili; simdi ayar) --- */
    bool box = true, nm = true, dist = true, hpBar = true, teamColor = true;
    bool snapline = false, headDot = false, espKey = false;
    float espDist = 150.f;         /* cizim mesafesi (birim) */
    float circleFov = 8.f;         /* FOV cemberi (aim FOV'undan AYRI) */
    bool  circle = false;
    float fillA = 0.35f;           /* dolgu saydamligi */

    /* --- Nisan modulu --- */
    bool aimSmooth = false, aimHead = true, aimTeam = false, aimHold = false;
    int  aimTarget = 0;             /* 0 = en yakin, 1 = en az can */
    int  aimKey = VK_RBUTTON;
    float aimRange = 300.f;         /* menzil siniri (birim) */
    float aimTilt = 80.f;           /* dikey sinirlama (tilt clamp, derece) */

    /* --- Oyuncu modulu --- */
    bool hpLock = false;           /* can sabitleme */
    bool posMem = false;           /* pozisyon hatirlaniyor mu */
    float posX = 0.f, posY = 0.f, posZ = 0.f;

    /* --- Sistem --- */
    int  menuKey = VK_INSERT;
    /* wmOn (watermark) KALDIRILDI: UI v1'de watermark yok, kalinti alan silindi.
       Eski cfg dosyalarindaki wmOn= satiri cfg_load tarafindan yok sayilir. */
    int  theme = 0;                /* 0 normal, 1 sikik, 2 ferah */
    float mx = 24.f, my = 96.f;    /* menu konumu (hatirlanir) */
};

extern Cfg  cfg;
extern Offs g_off;
extern std::string g_log;
extern DWORD g_pid;
extern volatile bool g_open;

/* ---- loader baglantisi (shared_ctl.h halkasi; cheat.cpp ctl thread'i) ----
   Alan sahipligi shared_ctl.h'de: status/pid/acknexBase/viewAnchor/flags
   alt bitleri LOADER yazar; log/logHead/entityCount/resolvedFields DLL yazar.
   Bu struct sadece UI goruntusudur (100 ms'de bir kopyalanir). */
struct CtlSnap {
    bool     ok = false;                  /* mapping + surum gecerli */
    uint32_t flags = 0, pid = 0, entity = 0, fields = 0, logHead = 0;
    uint64_t ackBase = 0, viewAnchor = 0;
    char     status[128] = {};
};
void ctl_snapshot(CtlSnap* out);          /* render thread: goruntuyu al */
void ctl_req_rescan();                    /* Yeniden coz: ZF_REQ_RESCAN */
void ctl_req_eject();                     /* Cikar: ZF_REQ_EJECT */

void cfg_save();
void cfg_load();
bool off_ok(const char* alan);
int  mod_ready_count();
void Note(const char* fmt, ...);

/* ================= UI ================= */
namespace ui {
void ui_init();     /* CreateContext'ten hemen sonra, bir kez */
void ui_show();     /* her karede */
void frame_style(); /* S + olcekle bagimli stil (ui_show icinde cagrilir) */

    /* renk tokenlari (spec: tek vurgu #8B5CF6) */
    namespace col {
        extern const ImVec4 bg, rail, card, sunken, hover;
        extern const ImVec4 border, highlight;
        extern const ImVec4 text, label, muted;
        extern const ImVec4 accent, accentSoft, accentHi;
        extern const ImVec4 ok, warn;
        /* asagidakiler spec token listesinde YOK; tutarlilik icin tokenlastirildi
           (ham {0,0,0,0}/{1,1,1,x} literalleri kaldirildi - denetim madde 9):
             clear  = saydam zemin (ChildBg/ScrollbarBg/ResizeGrip)
             scroll = beyaz %14 / %24 (scrollbar tutamac - beyaz+alfa ailesi)
             dim    = modal karartma */
        extern const ImVec4 clear, scroll, scrollH, dim;
    }

    /* olcek: S = clamp(round(ekranY/1080), 0.85, 1.5) */
    extern float S;
    extern float A;                 /* sayfa gecis alfa (rail/header/status = 1) */
    float px(float n);              /* n * S */

    ImU32 u32(const ImVec4& c);     /* A ile carpip IM_COL32 */
    ImU32 u32a(const ImVec4& c, float m);  /* A*m alfa */

    /* fontlar: base boyutla yuklenir, global olcek FontScaleMain ile uygulanir */
    extern ImFont* f20;    /* segoeuib 20 - sayfa basligi */
    extern ImFont* f14;    /* segoeui  14 - govde / varsayilan (Fonts[0]) */
    extern ImFont* f14b;   /* segoeuib 14 - kart basligi */
    extern ImFont* f13;    /* segoeui  13 - satir etiketi */
    extern ImFont* f13b;   /* segoeuib 13 - logo / kullanici */
    extern ImFont* f11;    /* segoeui  11 - sessiz metin */
    extern ImFont* f11b;   /* segoeuib 11 - bolum etiketi / durum */
}

