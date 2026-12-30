#pragma once
/* ZULA UI Tasarim Sistemi v2 - paylasilan durum + tokenlar.
   Tum yorumlar ASCII-only (c/g/i/o/s/u). */

#include <Windows.h>
#include <string>
#include <vector>
#include <initializer_list>
#include <cstdint>
#include <mutex>
#include "imgui.h"

/* ================= cheat.cpp'den tasinan veri ================= */
struct Offs {
    uintptr_t speed = 0, recoil = 0, ammo = 0, team = 0, health = 0, list = 0;
    void* cls = nullptr;
    void* listField = nullptr;
    bool fromIni = false;
};

struct Cfg {
    /* --- temel / eski anahtarlar (cheat.cpp cfg_save/load bunlari korur) --- */
    bool esp = false;              /* VISUAL ana anahtar: varsayilan KAPALI */
    bool teamOnly = false;         /* legacy: tek seferlik teamMode migasyonu */
    int  teamMode = 1;             /* 0=all, 1=enemy only (default), 2=team only */
    bool teamDebug = false;        /* draw T=<value> next to box */
    int  wall = 1;                 /* 0=hide behind wall, 1=distinct color, 2=normal opaque */
    char wallColorA[16] = "FF00FF";/* BGR hex for through-wall color (default magenta) */
    float wallAlpha = 255.f;       /* 0..255 through-wall alpha */
    bool aim = false;              /* AIM ana anahtar: varsayilan KAPALI */
    bool noRecoil = false, ammo = false, speed = false;
    float fov = 8.f, speedVal = 2.5f;

    /* --- VISUAL --- */
    bool box = true, nm = true, dist = true, hpBar = true, teamColor = true;
    bool snapline = false, headDot = false;
    float espDist = 300000.f;      /* eski mm alani: 300 m ile esit tutulur */
    float circleFov = 8.f;
    bool  circle = false;
    float fillA = 0.08f;
    bool  fill = false;            /* dolgu: varsayilan KAPALI */
    bool  chamfer = true;          /* kose kirpma */
    int   snapPos = 0;             /* 0 alt, 1 ust */
    bool  weaponName = false;      /* silah adi */
    bool  visFade = true;          /* gorunurluk solmasi */
    bool  filtEnemy = true, filtTeam = false, filtSelf = false;
    float maxDistM = 300.f;        /* 50..500 m */
    float fontScale = 100.f;       /* yuzde 80..160 */
    float thick = 2.f;             /* kenar kalinligi 1..6 px */
    char  modelPrefix[64] = "player"; /* bbox oyuncu model onekleri (virgullu) */
    /* --- G2: kutu oturmasi --- */
    float boxH = 210.f;            /* 120..400 birim, varsayilan 210 */
    float boxRatio = 0.42f;        /* 0.30..0.60, varsayilan 0.42 */
    bool  boxAuto = false;         /* acikken H_tahmin = 1.08*(cam_z-pos_z) */
    /* --- K3: kafa ustu avatar --- */
    bool  avatar = false;          /* avatar anahtari: varsayilan KAPALI */
    char  avatarPath[260] = "C:\\zula\\avatar.png";
    float avatarSize = 28.f;       /* 16..64 px, varsayilan 28 */
    bool  offscreenArrow = false;
    bool  behindWall = false;
    bool  whFlag = false;          /* legacy: yok sayilir, whMode kullanilir */
    int   whMode = 0;              /* 0=off, 1=flag+box, 2=flag-only (varsayilan 0) */
    bool  espDebug = false;        /* kutu yaninda n r a + base */
    bool  showOwnTeam = false;     /* P5: kendi takimini goster (varsayilan KAPALI) */
    bool  hideUnknown = false;     /* P5: belirsizleri gizle (varsayilan KAPALI) */
    bool  noFilterDraw = false;    /* A/L: suzgecsiz ciz (varsayilan KAPALI) */
    bool  showScore = true;        /* W5: puan goster (varsayilan ACIK) */
    int   colBox = 0, colName = 0, colSnap = 0, colHp = 0; /* palet indeksi */
    float colEnemy[3] = { 217.f/255.f, 97.f/255.f, 79.f/255.f };  /* #D9614F */
    float colTeamC[3] = { 127.f/255.f, 185.f/255.f, 138.f/255.f };/* #7FB98A */
    float colUnkC[3]  = { 154.f/255.f, 154.f/255.f, 160.f/255.f };/* #9A9AA0 */
    float colSkel[3]  = { 60.f/255.f, 200.f/255.f, 90.f/255.f };  /* #3CC85A iskelet yesili */
    bool  skeleton = true;         /* iskelet cizimi (varsayilan ACIK) */
    bool  flags = true;            /* gorunurluk bayragi stili */

    /* --- AIM --- */
    int   aimKeyMode = 0;          /* 0 basili tut, 1 ackapa */
    int   aimPoint = 0;            /* 0 kafa, 1 gogus, 2 en yakin */
    float aimFovPx = 120.f;        /* 20..400 px (artik uretilmiyor: fov*15) */
    bool  aimFovCircle = true;
    int   aimSmoothVal = 3;        /* 1..10: 1=kapat (aninda otur), buyuk = daha yavas */
    float aimMaxDist = 200.f;      /* metre */
    int   aimTarget = 0;           /* 0 nisangah en yakin, 1 en yakin, 2 en az can */
    bool  aimVis = false;
    float aimShake = 2.f;          /* 0..10 */
    bool  aimCurve = true;
    int   aimKey = VK_RBUTTON;
    bool  aimHead = true;
    int   aimPart = 0;             /* 0=Kafa, 1=Govde (menu radio) */
    int   aimMode = 1;             /* 0=herkes, 1=sadece dusman (ESP'den ayri) */
    bool  aimTeam = false, aimHold = false, aimPredict = false;
    float aimSmoothAmt = 0.30f;
    float aimRange = 40000.f;
    float aimTilt = 80.f;

    /* --- MISC --- */
    bool fpsHud = true;
    bool crosshair = false;
    int  crossStyle = 0;           /* 0 nokta, 1 arti */
    bool recoilPatch = false;      /* imza yok: hazir degil */
    bool spreadPatch = false;      /* imza yok: hazir degil */
    bool menuAnim = true;
    bool hideEspMenu = false;
    float crossLen = 10.f;
    float crossGap = 4.f;

    /* --- SKIN (offset yok: salt okunur hazir degil) --- */
    bool skinModel = false, skinKnife = false, skinWeapon = false;
    int  skinModelIdx = 0, skinKnifeIdx = 0, skinWeaponIdx = 0;

    /* --- SILAH / OYUNCU (eski alanlar korunur) --- */
    bool rapidFire = false, trigger = false;
    bool hpLock = false;
    float hpValue = 100.f;
    bool posMem = false;
    float posX = 0.f, posY = 0.f, posZ = 0.f;
    float saveX = 0.f, saveY = 0.f, saveZ = 0.f;
    bool  hasSaved = false;
    bool fullbright = false, thirdPerson = false;

    /* --- SISTEM / ARAYUZ --- */
    int   menuKey = VK_INSERT;
    int   theme = 0;
    float mx = 24.f, my = 96.f;
    int   maxTargets = 40;
    bool  textShadow = true;
    bool  statusBar = true;
    bool  keyHints = true;
    float dimBg = 0.35f;
    float dpiScale = 100.f;        /* yuzde 80..150 */
    int   lang = 0;                /* 0 TR, 1 EN */
};

extern Cfg  cfg;
extern Offs g_uioff;
extern std::string g_log;
extern std::mutex  g_logMtx;
extern DWORD g_pid;
extern volatile bool g_open;

struct LogGuard {
    LogGuard()  { g_logMtx.lock(); }
    ~LogGuard() { g_logMtx.unlock(); }
};

struct CtlSnap {
    bool     ok = false;
    uint32_t flags = 0, pid = 0, entity = 0, fields = 0, logHead = 0;
    uint64_t ackBase = 0, viewAnchor = 0;
    char     status[128] = {};
};
void ctl_snapshot(CtlSnap* out);
void ctl_req_rescan();void ctl_req_eject();

/* bbox kutusu katmani (src/esp_box.cpp) */
bool esp_box_ready(void);       /* export'ler cozuldu mu (durum satiri) */
int  esp_hp_off(void);          /* hpOff offset; 0 = bos (hp bar devre disi) */

void cfg_save();
void cfg_load();
bool off_ok(const char* alan);
bool cheat_ver_ok(void);            /* acknexVer eslesti mi (salt okuma modu) */
int  mod_ready_count();
void Note(const char* fmt, ...);
void aim_feed_revert();

/* ================= UI ================= */
namespace ui {
void ui_init();
void ui_show();
void frame_style();

/* UI'ye ozgu ayarlarin kalici dosyasi (cheat.cpp KORU alanlari degismez) */
void ui_cfg_save();
void ui_cfg_load();
void ui_reset_defaults();

/* sabit palet renk secici (0..6) */
const ImVec4& palette_color(int idx);
const char* palette_color_name(int idx, int lang);

    namespace col {
        extern const ImVec4 bg, panel, card, border, borderStrong;
        extern const ImVec4 text, muted, dim;
        extern const ImVec4 accent, accentDim, ok, warn;
        extern const ImVec4 enemy, team, unknown;
        extern const ImVec4 rail, sunken, hover, highlight, label;
        extern const ImVec4 accentSoft, accentHi;
        extern const ImVec4 clear, scroll, scrollH;
    }

    extern float S;
    extern float A;
    float px(float n);

    ImU32 u32(const ImVec4& c);
    ImU32 u32a(const ImVec4& c, float m);

    extern ImFont* f20;
    extern ImFont* f14;
    extern ImFont* f14b;
    extern ImFont* f13;
    extern ImFont* f13b;
    extern ImFont* f11;
    extern ImFont* f11b;
}

/* esp_e15.cpp durum cubugu telemetrisi + denetim olcumleri */
extern float g_e15_last_ms;
extern int   g_e15_nodes;
extern int   g_e15_drawn;
extern int   g_e15_reads_s;
extern int   g_e15_stat_proj, g_e15_stat_box, g_e15_stat_fill, g_e15_stat_snap;
extern int   g_e15_stat_name, g_e15_stat_dist, g_e15_stat_hp, g_e15_stat_hp_valid;
extern int   g_e15_stat_dot, g_e15_stat_head, g_e15_stat_shadow, g_e15_stat_dash;
extern int   g_e15_stat_team, g_e15_stat_enemy, g_e15_stat_unk, g_e15_stat_noviz;
extern int   g_e15_stat_circle, g_e15_stat_cross, g_e15_stat_mono;
extern int   g_e15_stat_weapon, g_e15_stat_arrow, g_e15_stat_aim;
extern int   g_e15_stat_aim_circle, g_e15_stat_filt_enemy, g_e15_stat_filt_team;
extern int   g_e15_stat_filt_self, g_e15_stat_visfade, g_e15_stat_behind;
extern int   g_e15_stat_hud, g_e15_stat_hidemenu;
extern float g_e15_stat_thick, g_e15_stat_font, g_e15_stat_namew;
extern float g_e15_stat_circle_r, g_e15_stat_cross_len, g_e15_stat_cross_gap;
extern float g_e15_stat_h_near, g_e15_stat_h_far;
extern float g_e15_stat_aim_r;
extern int   g_e15_aim_target_ok;

/* UI denetim / arayuz olcumleri */
namespace ui {
extern int   g_ui_stat_status, g_ui_stat_hints, g_ui_stat_dim, g_ui_stat_slide;
extern int   g_ui_stat_logo, g_ui_stat_watermark, g_ui_stat_fill, g_ui_stat_empty;
extern int   g_ui_stat_lang, g_ui_stat_dpi, g_ui_stat_anim;
extern int   g_ui_act_rescan, g_ui_act_proof, g_ui_act_cal, g_ui_act_clear;
extern int   g_ui_act_save, g_ui_act_load, g_ui_act_reset, g_ui_act_pos;
extern int   g_ui_act_audit, g_ui_act_reload;
extern int   g_ui_audit_total, g_ui_audit_ok, g_ui_audit_fail, g_ui_audit_del;
}

void esp_e15_force_calib_log(void);
void esp_e15_restore_all(void);   /* unload / whMode 0: bayraklari geri yaz */
bool esp_e15_is_target_alive(uintptr_t ptr); /* aimbot: DYING/DEAD/RESPAWNING atla */

