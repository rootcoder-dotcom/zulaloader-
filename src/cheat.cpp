#include <Windows.h>
#include <d3d9.h>
#ifndef DIRECTINPUT_VERSION
#define DIRECTINPUT_VERSION 0x0800
#endif
#include <dinput.h>
#include <vector>
#include <string>
#include <map>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <ctime>
#include <cmath>
#include <mutex>
#include <atomic>
#include <cstdio>
#include <cstdint>
#include <algorithm>
#include <cstdlib>
#include <TlHelp32.h>
#include <psapi.h>
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx9.h"
#include "MinHook.h"
#include "ui_theme.h"
#include "shared_ctl.h"    /* loader<->menu: Local\zula_ctl (PROMPT 1) */

/* Oyun renderer'i acknex.dll -> Direct3DCreate9 (DX9).
   d3d11/dxgi hic import edilmiyor; DX11 yolu tamamen silindi. */
#pragma comment(lib, "d3d9.lib")
#pragma comment(lib, "version.lib")   /* acknex_ver: FileVersion okumak icin */
#pragma comment(lib, "dinput8.lib")
#pragma comment(lib, "dxguid.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static HMODULE g_ga = nullptr;
/* g_open: hotkey thread YAZAR, render thread OKUR -> volatile.
   g_toggle: thread istegi (+1 ac, -1 kapat); user32 hook'lari (menu_open_side
   vs.) tek thread'de kalsin diye render thread'inde islenir. */
volatile bool  g_open = false;
static volatile int   g_toggle = 0;
static HANDLE        g_hkThread = NULL;
static HANDLE        g_workerThread = NULL;
static bool  g_ready = false, g_unload = false;
std::string g_log;
static HWND g_wnd = nullptr;
static WNDPROC g_origProc = nullptr;
DWORD   g_pid = 0;

/* ================= BOLUM 1: fare (user32) hook =================
   Oyun FPS'lik her karede ShowCursor(FALSE), ClipCursor(...) ve mouselook
   icin SetCursorPos cagirir. Menu acikken bu uc cagri da emilir:
     SetCursorPos -> TRUE don (islem yapma): oyun imleci merkeze cekmesin
     ClipCursor   -> o_clip(NULL): kirpmayi birak (imleci serbest birak)
     ShowCursor   -> oyunun sayaci negatifleme: imlec gorunur kalsin
   Hook'lar MinHook ile, hedefler GetProcAddress ile (surum bagimsiz). */
static BOOL (__stdcall* g_oSetPos)(int, int) = nullptr;
static BOOL (__stdcall* g_oClip)(const RECT*) = nullptr;
static int  (__stdcall* g_oShow)(BOOL) = nullptr;
static HCURSOR (__stdcall* g_oSetCursor)(HCURSOR) = nullptr;

/* SANAL IMLEC (feed_input): oyun/imlec merkeze cekilse bile delta
   biriktirilir; imlec her karede pencere merkezine geri cekilir
   (hk_setpos yutar -> g_oSetPos ile bypass). */
static ImVec2    g_vcur{ 0.f, 0.f };
static bool      g_vcurInit = false;
static ULONGLONG g_vcurLogUntil = 0;   /* 2 sn hov dogrulama penceresi */
static bool g_cursorHooked = false;

static BOOL __stdcall hk_setpos(int x, int y)
{
    if (g_open) return TRUE;                 /* menu acikken merkeze cekmesin */
    return g_oSetPos ? g_oSetPos(x, y) : FALSE;
}
static HCURSOR __stdcall hk_setcursor(HCURSOR c)
{
    if (g_open) {
        if (g_oSetCursor) g_oSetCursor(NULL); /* imleci gizle (biz ciziyoruz) */
        return NULL;
    }
    return g_oSetCursor ? g_oSetCursor(c) : c;
}
static BOOL __stdcall hk_clip(const RECT* r)
{
    if (g_open) {
        /* oyun kirpmasini yut; bizim kirpmamiz feed_input'ta uygulanir */
        if (g_wnd) {
            RECT rc;
            if (GetClientRect(g_wnd, &rc)) {
                POINT tl{ rc.left, rc.top }, br{ rc.right, rc.bottom };
                ClientToScreen(g_wnd, &tl); ClientToScreen(g_wnd, &br);
                RECT scr{ tl.x, tl.y, br.x, br.y };
                return g_oClip ? g_oClip(&scr) : FALSE;
            }
        }
        return g_oClip ? g_oClip(NULL) : TRUE;
    }
    return g_oClip ? g_oClip(r) : FALSE;
}
static int __stdcall hk_show(BOOL s)
{
    int r = g_oShow ? g_oShow(s) : (s ? 1 : -1);
    /* sayac her cagrida 1 degisir; negatiflestiginde durur -> sonsuz degil */
    if (g_open) while (r < 0 && g_oShow) r = g_oShow(TRUE);
    return r;
}

/* --- DX9 zinciri ---
   Direct3DCreate9 (MinHook, .text'e tek yama) -> IDirect3D9 yakalanir
   -> kopya vtable + CreateDevice(16) isaretcisi cevrilir
   -> oyunun device'i yakalanir
   -> device kopya vtable + Present(17)/Reset(16) cevrilir (cihaz .text'ine dokunulmaz) */
static IDirect3D9*       g_d3dIfc = nullptr;
static IDirect3DDevice9* g_dev9 = nullptr;
static void* g_createT = nullptr;                 /* Direct3DCreate9 (MinHook hedefi) */
static void* g_createO = nullptr;
static void* g_createExT = nullptr;               /* Direct3DCreate9Ex (DX9Ex kullaniyorsa) */
static void* g_createExO = nullptr;
static void* g_vtD3D[32] = { 0 };                 /* IDirect3D9 kopya vtable */
static void* g_vtD3DEx[24] = { 0 };               /* IDirect3D9Ex kopya vtable */
static void* g_vtDev[64] = { 0 };                 /* IDirect3DDevice9 kopya vtable */
static bool  g_devHooked = false;
static void* g_hookRT = nullptr;               /* Reset(16) .text hedefi */
static void* g_hookPT = nullptr;               /* Present(17) .text hedefi */

using t_d3dcreate = IDirect3D9* (WINAPI*)(UINT);
using t_d3dcreateex = HRESULT (WINAPI*)(UINT, IDirect3D9Ex**);
using t_createdev = HRESULT (__stdcall*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD,
                                         D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
using t_createdevex = HRESULT (__stdcall*)(IDirect3D9Ex*, UINT, D3DDEVTYPE, HWND, DWORD,
                                           D3DPRESENT_PARAMETERS*, D3DDISPLAYMODEEX*,
                                           IDirect3DDevice9Ex**);
using t_reset9  = HRESULT (__stdcall*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using t_present9 = HRESULT (__stdcall*)(IDirect3DDevice9*, const RECT*, const RECT*,
                                        HWND, const RGNDATA*);
static t_createdev g_origCreateDev = nullptr;
static t_createdevex g_origCreateDevEx = nullptr;
static t_reset9    g_origReset9 = nullptr;
static t_present9  g_origPresent9 = nullptr;
static bool g_imInit = false;
static std::mutex g_pm;

/* Faz 9: yalnizca Direct3DCreate9 yakalama (log) - vtable CEVRILMEZ.
   Yasarsa  -> suclu vtable isaretci cevirme.
   Olurse   -> suclu hook'un kendisi (.text yamasi + erken init aninda cagri). */
/* Mod ayarlari (ayristirma sonucu):
   9  = log-only  -> 60 sn yasadi, vtable'a dokunulmadi  (kontrol)
   10 = kopya vtable isaretci cevirme -> 2 kosuda da oldurdu (SUCLU)
   11 = .text MinHook: slot adresinin kendisine hook, vtable'a DOKUNULMAZ */
static int g_dx9mode = 11;   /* 9 = log-only, 10 = kopya vtable, 11 = .text hook */

static void* g_dom = nullptr;
static void* g_img = nullptr;

using t_dg = void* (*)();
using t_asm = void* (*)(void*, size_t*);
using t_aimg = void* (*)(void*);
using t_imgCnt = size_t (*)(void*);
using t_imgAt = void* (*)(void*, size_t);
using t_clsCnt = size_t (*)(void*);
using t_clsAt = void* (*)(void*, size_t);
using t_clsImg = void* (*)(void*);
using t_tname = const char* (*)(void*);
using t_nspace = const char* (*)(void*);
using t_clsP = void* (*)(void*, const char*, const char*);
using t_ftype = size_t (*)(void*);
using t_vtype = void* (*)(void*);
using t_pcount = int (*)(void*);
using t_pname = const char* (*)(void*, int);
using t_meth = void* (*)(void*, const char*, int);
using t_static = void* (*)(void*);
using t_class = void* (*)(void*, void*);
using t_str = void* (*)(void*);
using t_nstr = void* (*)(void*);
using t_imgName = const char* (*)(void*);
using t_parent = void* (*)(void*);
using t_fldIter = void* (*)(void*, void**);
using t_fName = const char* (*)(void*);
using t_fOff = size_t (*)(void*);
using t_fStat = void (*)(void*, void*);

static t_dg p_dg = nullptr;
static t_asm p_asm = nullptr;
static t_aimg p_aimg = nullptr;
/* sinif sayaci ve sinif erisimi her ikisi de IMAGE uzerindedir:
   il2cpp_image_get_class_count(image) / il2cpp_image_get_class(image, i)
   (il2cpp_class_get_class_count diye bir export YOKTUR - daha once yanlis
   isme baglandigi icin p_clsCnt hep nullptr kaliyordu) */
static t_clsCnt p_clsCnt = nullptr;
static t_clsAt p_clsAt = nullptr;
static t_clsImg p_clsImg = nullptr;
static t_tname p_tname = nullptr;
static t_nspace p_nspace = nullptr;
static t_clsP p_clsP = nullptr;
static t_ftype p_ftype = nullptr;
static t_vtype p_vtype = nullptr;
static t_pcount p_pcount = nullptr;
static t_pname p_pname = nullptr;
static t_meth p_meth = nullptr;
static t_static p_static = nullptr;
static t_class p_class = nullptr;
static t_str p_str = nullptr;
static t_nstr p_nstr = nullptr;
static t_imgName p_imgName = nullptr;
static t_parent p_parent = nullptr;
static t_fldIter p_fields = nullptr;
static t_fName p_fName = nullptr;
static t_fOff p_fOff = nullptr;
static t_fStat p_fStat = nullptr;

/* Offs/Cfg ui_theme.h'e tasindi (UI ile paylasilir).
   g_uioff: ui_pages.cpp offset tablosunun okudugu kopya (ui_state.cpp
   dis oldugu icin burada tanimlanir; cozum sonrasi g_off'den senkronlanir). */
Offs g_off;
Offs g_uioff;
std::mutex g_logMtx;   /* ui_theme.h LogGuard -> Note() hotkey thread'den de yazilir */
static std::vector<void*> g_images;
static std::map<std::string, void*> g_classes;
static std::vector<void*> g_players;
static void* g_local = nullptr;
static int g_localTeam = 0;

/* Cfg ui_theme.h'e tasindi (UI ile paylasilir). */
Cfg cfg;

struct V3 { float x, y, z; };
struct M4 { float m[4][4]; };
struct Cam { M4 view, proj; V3 pos; };

static bool w2s(const Cam& c, const V3& p, ImVec2& o)
{
    M4 vp;
    float x, y, z, cw;

    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            vp.m[i][j] = 0.f;
            for (int k = 0; k < 4; k++)
                vp.m[i][j] += c.proj.m[i][k] * c.view.m[k][j];
        }

    x = p.x * vp.m[0][0] + p.y * vp.m[1][0] + p.z * vp.m[2][0] + vp.m[3][0];
    y = p.x * vp.m[0][1] + p.y * vp.m[1][1] + p.z * vp.m[2][1] + vp.m[3][1];
    z = p.x * vp.m[0][2] + p.y * vp.m[1][2] + p.z * vp.m[2][2] + vp.m[3][2];
    cw = p.x * vp.m[0][3] + p.y * vp.m[1][3] + p.z * vp.m[2][3] + vp.m[3][3];

    if (cw < 0.01f) return false;

    o.x = (x / cw * 0.5f + 0.5f) * ImGui::GetIO().DisplaySize.x;
    o.y = (1.f - (y / cw * 0.5f + 0.5f)) * ImGui::GetIO().DisplaySize.y;
    return true;
}

/* esp_e15.cpp: gercek D3D9 viewport (ImGui DisplaySize degil).
   Pencere simge durumunda/kucukken DisplaySize 160x28 kalabiliyor; ESP
   projeksiyonu arka tampon/viewport olculerini kullanmali. */
void esp_e15_get_viewport(float* vx, float* vy, float* vw, float* vh)
{
    float x = 0.f, y = 0.f, w = 2560.f, h = 1440.f;
    if (g_dev9) {
        __try {
            D3DVIEWPORT9 vp{};
            if (SUCCEEDED(g_dev9->GetViewport(&vp)) && vp.Width > 1 && vp.Height > 1) {
                x = (float)vp.X; y = (float)vp.Y;
                w = (float)vp.Width; h = (float)vp.Height;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    if (vx) *vx = x;
    if (vy) *vy = y;
    if (vw) *vw = w;
    if (vh) *vh = h;
}

/* ================= BOLUM 0: loader halkasi (shared_ctl.h) =================
   Alan sahipligi (spec): magic/ver/flags(alt bitler)/pid/acknexBase/
   viewAnchor/status -> yalnizca LOADER yazar; log/logHead/entityCount/
   resolvedFields -> yalnizca DLL yazar. ZF_REQ_* DLL set eder, loader
   isleyip temizler. Mapping yoksa menu calisir (LOADER YOK bandi).
   Kilit sirasi TEK yonlu: g_pm -> g_ctlMx. Note() asla g_ctlMx ALTINDA
   cagrilamaz (Note->log_push->ring_push->g_ctlMx geri donus -> kilit). */
static HANDLE  g_ctlH  = nullptr;        /* mapping handle (DLL acar) */
static Zctl*   g_ctl   = nullptr;        /* goruntulenir */
static SRWLOCK g_ctlMx = SRWLOCK_INIT;
static int     g_ctlState = 0;           /* 0 yok, 1 bagli, 2 surum uyumsuz */
static ULONGLONG g_ctlTickN = 0;         /* 10 tick = ~1 sn tazeleme */
static volatile bool g_reqRescan = false;
static volatile bool g_reqEject  = false;
static std::atomic<unsigned> g_entN{ 0 };
static int g_rescanPhase = 0;            /* 0 idle, 1 yaz, 2 loader bekle */
static int g_ejectPhase  = 0;

static void resolve();                   /* asagida (764) tanimlanir */

/* mapping kapat (kilit ALTIinda cagirin) */
static void ctl_close_locked()
{
    if (g_ctl)  { UnmapViewOfFile(g_ctl); g_ctl = nullptr; }
    if (g_ctlH) { CloseHandle(g_ctlH);    g_ctlH = nullptr; }
}

/* mapping ac + surum denetimi (kilit ALTIinda).
   mismatch: magic/ver gecersizse true (loader var ama uyusmuyor). */
static bool ctl_open_locked(bool* mismatch)
{
    *mismatch = false;
    g_ctlH = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, ZCTL_NAME);
    if (!g_ctlH) return false;
    g_ctl = (Zctl*)MapViewOfFile(g_ctlH, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Zctl));
    if (!g_ctl) { CloseHandle(g_ctlH); g_ctlH = nullptr; return false; }
    if (g_ctl->magic != ZCTL_MAGIC || g_ctl->ver != ZCTL_VER) {
        UnmapViewOfFile(g_ctl); g_ctl = nullptr;
        CloseHandle(g_ctlH);    g_ctlH = nullptr;
        *mismatch = true;
        return false;
    }
    return true;
}

/* halkaya tek satir yaz (192): slot = head % 64, 64'de sarsilir.
   sarmalayici: g_ctlMx (Note -> log_push -> burasi). */
static void ring_push(const char* b)
{
    AcquireSRWLockExclusive(&g_ctlMx);
    if (g_ctl) {
        unsigned slot = g_ctl->logHead % 64;
        snprintf(g_ctl->log[slot], sizeof(g_ctl->log[0]), "%s", b);
        g_ctl->logHead++;
    }
    ReleaseSRWLockExclusive(&g_ctlMx);
}

/* Kapi 3 kaniti: cheat.log'a acknex_base + viewAnchor (RVA 0x252088
   = camera EV+0x918). worker resolve sonrasi + RESCAN'de cagrilir. */
static void ctl_log_anchor(const char* tag)
{
    HMODULE hm = GetModuleHandleA("acknex.dll");
    uint64_t b = hm ? (uint64_t)(uintptr_t)hm : 0;
    Note("[%s] acknex_base=0x%llX viewAnchor=0x%llX", tag,
         (unsigned long long)b, (unsigned long long)(b + 0x252088));
}

/* 100 ms'lik durum makinesi (ctl thread):
   1) mapping yonetimi - KILIT ALTINDA (durum 0 iken her tick ac dener,
      bagliyken 10 tick'te bir kapat+ac: loader cikisinda DLL handle'i
      nesneyi ayakta tuttugu icin LOADER YOK gecikmesiz gorulur).
   2) gecis notlari - KILITSIZ (Note ring'e yazar, kilit zaten birakildi).
   3) yerel istek tuketimi - KILITSIZ; RESCAN g_pm ALTINDA resolve +
      ctl_log_anchor (izin verilen siralama: g_pm -> g_ctlMx).
   4) alan yazimi + ZF_REQ_* faz handshake'i - KILIT ALTINDA. */
static void ctl_tick()
{
    int  trans = 0;                     /* 1 baglandi, 2 koptu, 3 uyumsuz */

    /* --- 1) mapping yonetimi (kilit altinda) --- */
    AcquireSRWLockExclusive(&g_ctlMx);
    {
        bool doOpen = false;
        if (!g_ctl) doOpen = true;                       /* her tick ac dene */
        else if (++g_ctlTickN >= 10) {                   /* ~1 sn tazele */
            g_ctlTickN = 0;
            ctl_close_locked();
            doOpen = true;
        }
        if (doOpen) {
            bool mm = false;
            bool ok = ctl_open_locked(&mm);
            int ns = ok ? 1 : (mm ? 2 : 0);
            if (ns != g_ctlState) {
                if (ns == 1)          trans = 1;         /* -> bagli */
                else if (g_ctlState == 1) trans = 2;     /* bagli -> koptu */
                else if (ns == 2)     trans = 3;         /* -> surum uyumsuz */
                g_ctlState = ns;
            }
        }
    }
    ReleaseSRWLockExclusive(&g_ctlMx);

    /* --- 2) gecis notlari (kilit disi) --- */
    if (trans == 1)      Note("[ctl] baglandi - loader mapping acik");
    else if (trans == 2) Note("[ctl] loader kapandi - istekler devre disi");
    else if (trans == 3) Note("[ctl] SURUM UYUMSUZ - baglanilmadi (magic/ver)");

    /* --- 3) yerel istek tuketimi (kilit disi, bir kez) --- */
    if (g_reqRescan) {
        g_reqRescan = false;
        g_rescanPhase = 1;
        Note("[ctl] Yeniden coz istendi - offset yeniden cozuluyor");
        {
            std::lock_guard<std::mutex> lk(g_pm);
            resolve();
            ctl_log_anchor("rescan");
        }
    }
    if (g_reqEject) {
        g_reqEject = false;
        g_ejectPhase = 1;
        Note("[ctl] Cikar istendi - DLL bosaltiliyor (oyun ayakta kalir)");
        g_unload = true;
    }

    /* --- 4) alan yazimi + faz handshake'i (kilit altinda) --- */
    AcquireSRWLockExclusive(&g_ctlMx);
    if (g_ctl) {
        unsigned nf = 0;
        if (g_off.speed)  nf++;
        if (g_off.recoil) nf++;
        if (g_off.ammo)   nf++;
        if (g_off.team)   nf++;
        if (g_off.health) nf++;
        if (g_off.list)   nf++;
        g_ctl->resolvedFields = nf;             /* DLL sahipligi */
        g_ctl->entityCount   = g_entN.load();
        g_uioff = g_off;                        /* UI offset tablosu (KORU) */

        /* faz 1: bit yaz -> faz 2; faz 2: loader temizleyene kadar bekle
           (bit hala set ise yeniden yaz - loader'in bayrak guncellemesiyle
           yarismasin; clear ise idle). Interlocked: kayip bit yok. */
        if (g_rescanPhase == 1) {
            InterlockedOr((volatile LONG*)&g_ctl->flags, (LONG)ZF_REQ_RESCAN);
            g_rescanPhase = 2;
        } else if (g_rescanPhase == 2) {
            if (g_ctl->flags & ZF_REQ_RESCAN)
                InterlockedOr((volatile LONG*)&g_ctl->flags, (LONG)ZF_REQ_RESCAN);
            else g_rescanPhase = 0;
        }
        if (g_ejectPhase == 1) {
            InterlockedOr((volatile LONG*)&g_ctl->flags, (LONG)ZF_REQ_EJECT);
            g_ejectPhase = 2;
        } else if (g_ejectPhase == 2) {
            if (g_ctl->flags & ZF_REQ_EJECT)
                InterlockedOr((volatile LONG*)&g_ctl->flags, (LONG)ZF_REQ_EJECT);
            else g_ejectPhase = 0;
        }
    } else {
        g_rescanPhase = 0;                      /* loader yok -> istek yok */
        g_ejectPhase  = 0;
    }
    ReleaseSRWLockExclusive(&g_ctlMx);
}

/* render thread: goruntuyu al (100 ms'de bir ui_show cagirir) */
void ctl_snapshot(CtlSnap* out)
{
    if (!out) return;
    *out = CtlSnap{};
    AcquireSRWLockShared(&g_ctlMx);
    if (g_ctl && g_ctlState == 1) {
        out->ok          = true;
        out->flags       = g_ctl->flags;
        out->pid         = g_ctl->pid;
        out->entity      = g_ctl->entityCount;
        out->fields      = g_ctl->resolvedFields;
        out->logHead     = g_ctl->logHead;
        out->ackBase     = g_ctl->acknexBase;
        out->viewAnchor  = g_ctl->viewAnchor;
        memcpy(out->status, g_ctl->status, sizeof(out->status) - 1);
        out->status[sizeof(out->status) - 1] = '\0';
    }
    ReleaseSRWLockShared(&g_ctlMx);
}

/* menu butonlari: yerel istek -> ctl_tick bir kez tuketir */
void ctl_req_rescan() { g_reqRescan = true; }
void ctl_req_eject()  { g_reqEject  = true; }

/* ctl thread: 100 ms dongu; cikista lock altinda mapping'i kapatir */
static DWORD WINAPI ctl_thread(LPVOID)
{
    Note("[ctl] halka thread'i basladi (100 ms)");
    for (;;) {
        ctl_tick();
        if (g_unload) break;
        Sleep(100);
    }
    AcquireSRWLockExclusive(&g_ctlMx);
    ctl_close_locked();
    g_ctlState = 0;
    ReleaseSRWLockExclusive(&g_ctlMx);
    Note("[ctl] halka kapatildi (DLL bosaltildi)");
    return 0;
}

/* Tek log yolu: g_log (menu) + C:\zula\cheat.log (kanit).
   CAP ortak - Note ile NoteBig arasinda tutarsiz silinme olmasin. */
#define LOG_CAP 40000
static std::ofstream g_logF;              /* kalici handle - ac/kapa yok */
static SRWLOCK       g_logMx = SRWLOCK_INIT;  /* g_log yarisi (g_ctlMx'den once) */
static void log_push(const char* b)
{
    AcquireSRWLockExclusive(&g_logMx);
    g_log += b;
    g_log += "\n";
    if (g_log.size() > LOG_CAP) g_log.erase(0, g_log.size() - LOG_CAP);
    ReleaseSRWLockExclusive(&g_logMx);

    ring_push(b);       /* loader halkasi (shared_ctl.h) - 64'te sarsilir */

    if (!g_logF.is_open())
        g_logF.open("C:\\zula\\cheat.log", std::ios::app);
    if (g_logF) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        g_logF << "[" << t.wHour << ":" << t.wMinute << ":" << t.wSecond << "] " << b << "\n";
        g_logF.flush();     /* kanit anlik diskte kalsin */
    }
}

void Note(const char* fmt, ...)
{
    char b[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf_s(b, sizeof(b), _TRUNCATE, fmt, a);
    va_end(a);
    log_push(b);
}

/* Kare ici / tekrar eden satirlar: saniyede 1 (log sismesin). Boot/hook/kabul Note() kullanir. */
void NoteLim(const char* fmt, ...)
{
    static ULONGLONG s_lastMs = 0;
    static LONG s_drop = 0;
    ULONGLONG now = GetTickCount64();
    if (s_lastMs != 0 && (now - s_lastMs) < 1000) {
        InterlockedIncrement(&s_drop);
        return;
    }
    LONG dropped = InterlockedExchange(&s_drop, 0);
    s_lastMs = now;

    char b[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf_s(b, sizeof(b), _TRUNCATE, fmt, a);
    va_end(a);
    if (dropped > 0) {
        char m[300];
        _snprintf_s(m, sizeof(m), _TRUNCATE, "%s (+%ld drop)", b, dropped);
        log_push(m);
    } else {
        log_push(b);
    }
}

/* Uzun satir dump'lari (48 dword'luk entity satiri ~600 bayt; 256'ya sigmaz). */
static void NoteBig(const char* fmt, ...)
{
    char b[1024];
    va_list a;
    va_start(a, fmt);
    vsnprintf_s(b, sizeof(b), _TRUNCATE, fmt, a);
    va_end(a);
    log_push(b);
}

/* ============ BOLUM 1: fare hook kurulumu + imlec rutini ============ */
static void hook_user32()
{
    if (g_cursorHooked) return;
    HMODULE u = GetModuleHandleA("user32.dll");
    if (!u) return;
    struct { const char* n; void* det; void** org; } tb[] = {
        { "SetCursorPos", (void*)hk_setpos,   (void**)&g_oSetPos   },
        { "ClipCursor",   (void*)hk_clip,     (void**)&g_oClip     },
        { "ShowCursor",   (void*)hk_show,     (void**)&g_oShow     },
        { "SetCursor",    (void*)hk_setcursor,(void**)&g_oSetCursor},
    };
    int ok = 0;
    for (auto& t : tb) {
        void* tgt = (void*)GetProcAddress(u, t.n);
        if (!tgt) continue;
        if (MH_CreateHook(tgt, t.det, t.org) == MH_OK &&
            MH_EnableHook(tgt) == MH_OK) ok++;
    }
    g_cursorHooked = (ok == 4);
    Note("[fare] user32 hook %d/4 (SetCursorPos/ClipCursor/ShowCursor/SetCursor)", ok);
}

/* INSERT acilista: kirpmayi birak, imleci pencere merkezine al, sayaci ac. */
static void menu_open_side()
{
    hook_user32();
    /* fiziksel imlec oyun alaninda kalsin (delta gercek) */
    if (g_oClip && g_wnd) {
        RECT rc;
        if (GetClientRect(g_wnd, &rc)) {
            POINT tl{ rc.left, rc.top }, br{ rc.right, rc.bottom };
            ClientToScreen(g_wnd, &tl); ClientToScreen(g_wnd, &br);
            RECT scr{ tl.x, tl.y, br.x, br.y };
            g_oClip(&scr);
        } else {
            g_oClip(NULL);
        }
    } else if (g_oClip) {
        g_oClip(NULL);
    }
    if (g_oShow) { int r = g_oShow(TRUE); while (r < 0) r = g_oShow(TRUE); }
    if (g_oSetCursor) g_oSetCursor(NULL);
    if (g_oSetPos && g_wnd) {
        RECT r;
        if (GetClientRect(g_wnd, &r)) {
            POINT c{ (r.right - r.left) / 2, (r.bottom - r.top) / 2 };
            ClientToScreen(g_wnd, &c);
            g_oSetPos(c.x, c.y);
        }
    }
    g_vcurInit = false;   /* sanal imlec acilista merkezden baslar */
    Note("[fare] menu acildi - imlec serbest");
}

/* INSERT kapanista: kirpmayi birak, oku geri ver, sayac >= 0. */
static void menu_close_side()
{
    if (g_oClip) g_oClip(NULL);
    if (g_oSetCursor) g_oSetCursor(LoadCursorA(NULL, IDC_ARROW));
    if (g_oShow) {
        int r = g_oShow(TRUE);
        while (r < 0) r = g_oShow(TRUE);   /* sayac >= 0 */
    }
    if (ImGui::GetCurrentContext()) ImGui::GetIO().MouseDrawCursor = false;
    g_vcurInit = false;
    Note("[fare] menu kapandi - imlec oyunun kontrolunde");
}

/* --- HOTKEY THREAD ---
   WM_KEYDOWN yalnizca ODakli pencereye gider: konsol/launcher ondeyken
   oyun INSERT'i gormez. GetAsyncKeyState her thread'den global okunur ->
   INSERT odaktan bagimsiz yakalanir. RegisterHotKey KULLANILMAZ (sistem
   genelinde oyunun tusunu calar). */
static DWORD WINAPI hotkey_thread(LPVOID)
{
    bool wasKey = false, wasEsc = false;
    for (;;) {
        if (g_unload) return 0;
        bool down = (GetAsyncKeyState(cfg.menuKey) & 0x8000) != 0;
        if (down && !wasKey) g_toggle = g_open ? -1 : 1;   /* kenar: bir kez */
        wasKey = down;

        /* ESC: menu aciksa kapat (oyunun menu tusuyla carpismasin) */
        bool esc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if (esc && !wasEsc && g_open) g_toggle = -1;
        wasEsc = esc;

        Sleep(15);
    }
}

static std::string i2s(void* s)
{
    if (!s) return "";
    int32_t n = *(int32_t*)((char*)s + 0x10);
    if (n <= 0 || n > 512) return "";
    const wchar_t* w = (const wchar_t*)((char*)s + 0x14);
    int need = WideCharToMultiByte(CP_UTF8, 0, w, n, NULL, 0, NULL, NULL);
    std::string out((size_t)need, 0);
    WideCharToMultiByte(CP_UTF8, 0, w, n, out.data(), need, NULL, NULL);
    return out;
}

static bool il2_init()
{
    /* Tek seferlik kontrol - bekleme YOK: bu oyun Acknex motoru,
       GameAssembly hic gelmeyecek (120 deneme x 500 ms = 60 sn gecikme
       ve 120 modul taramasi gereksizdi). */
    if (!GetModuleHandleA("acknex.dll")) {
        Note("[i] acknex yok, cozumleyici kapali");
        return false;
    }
    g_ga = GetModuleHandleA("GameAssembly.dll");
    if (!g_ga) {
        Note("[-] GameAssembly yok (tek kontrol - bekleme yok)");
        return false;
    }

    p_dg     = (t_dg)GetProcAddress(g_ga, "il2cpp_domain_get");
    p_asm   = (t_asm)GetProcAddress(g_ga, "il2cpp_domain_get_assemblies");
    p_aimg  = (t_aimg)GetProcAddress(g_ga, "il2cpp_assembly_get_image");
    p_clsCnt= (t_clsCnt)GetProcAddress(g_ga, "il2cpp_image_get_class_count");
    p_clsAt = (t_clsAt)GetProcAddress(g_ga, "il2cpp_image_get_class");
    p_clsImg= (t_clsImg)GetProcAddress(g_ga, "il2cpp_class_get_image");
    p_tname = (t_tname)GetProcAddress(g_ga, "il2cpp_class_get_name");
    p_nspace= (t_nspace)GetProcAddress(g_ga, "il2cpp_class_get_namespace");
    p_clsP  = (t_clsP)GetProcAddress(g_ga, "il2cpp_class_from_name");
    p_ftype = (t_ftype)GetProcAddress(g_ga, "il2cpp_field_get_type");
    p_vtype = (t_vtype)GetProcAddress(g_ga, "il2cpp_type_get_object");
    p_pcount= (t_pcount)GetProcAddress(g_ga, "il2cpp_method_get_param_count");
    p_pname = (t_pname)GetProcAddress(g_ga, "il2cpp_method_get_param_name");
    p_meth  = (t_meth)GetProcAddress(g_ga, "il2cpp_class_get_method_from_name");
    p_static= (t_static)GetProcAddress(g_ga, "il2cpp_method_get_param");
    p_class = (t_class)GetProcAddress(g_ga, "il2cpp_object_get_class");
    p_str   = (t_str)GetProcAddress(g_ga, "il2cpp_string_new");
    p_nstr  = (t_nstr)GetProcAddress(g_ga, "il2cpp_object_new");

    /* resolve() icin: alan listesi + statik/instance deger + image adi */
    p_imgName = (t_imgName)GetProcAddress(g_ga, "il2cpp_image_get_name");
    p_parent  = (t_parent)GetProcAddress(g_ga, "il2cpp_class_get_parent");
    p_fields  = (t_fldIter)GetProcAddress(g_ga, "il2cpp_class_get_fields");
    p_fName   = (t_fName)GetProcAddress(g_ga, "il2cpp_field_get_name");
    p_fOff    = (t_fOff)GetProcAddress(g_ga, "il2cpp_field_get_offset");
    p_fStat   = (t_fStat)GetProcAddress(g_ga, "il2cpp_field_static_get_value");
    if (!p_fields || !p_fName || !p_fOff)
        Note("[-] alan exportlari eksik (class_get_fields/field_get_name/field_get_offset)");

    if (!p_dg || !p_asm || !p_aimg || !p_clsCnt || !p_clsAt || !p_clsImg || !p_tname || !p_nspace) {
        Note("[-] il2cpp exportlari eksik");
        return false;
    }

    size_t n = 0;
    void* arr = p_asm(p_dg(), &n);
    g_images.clear();
    for (size_t i = 0; i < n; i++) {
        void* img = p_aimg(((void**)arr)[i]);
        if (img) g_images.push_back(img);
    }
    Note("[+] %zu image", g_images.size());
    return !g_images.empty();
}

static void* scan_img(void* img, const char* name)
{
    if (!img) return nullptr;
    size_t n = p_clsCnt(img);
    for (size_t i = 0; i < n; i++) {
        void* c = p_clsAt(img, i);
        if (c && !strcmp(p_tname(c), name)) return c;
    }
    return nullptr;
}

static void* il2_class(const char* ns, const char* name)
{
    if (!name || !*name) return nullptr;

    std::string key = std::string(ns ? ns : "") + "|" + name;
    auto it = g_classes.find(key);
    if (it != g_classes.end()) return it->second;

    void* found = nullptr;
    if (ns && *ns && p_clsP && g_img) found = p_clsP(g_img, ns, name);

    if (!found) {
        for (void* img : g_images) {
            found = scan_img(img, name);
            if (found) break;
        }
    }

    g_classes[key] = found;
    return found;
}

static void* il2_meth(void* cls, const char* name, int argc)
{
    if (!cls || !p_meth) return nullptr;
    void* m = p_meth(cls, name, argc);
    return m ? *(void**)m : nullptr;
}

static int kind_of(void* cls, const char* field)
{
    void* f = nullptr;
    void* t = nullptr;
    void* vt = nullptr;
    const char* tn = nullptr;

    if (!cls || !field || !p_ftype || !p_vtype) return 0;

    f = (void*)p_ftype(cls);   /* doldurulacak */
    (void)f;

    /* alan bul */
    {
        size_t n = p_clsCnt ? 0 : 0;
        (void)n;
    }

    /* il2cpp_field_get_type yerine class_get_field_from_name kullan */
    return 0;
}

static void* find_field(void* cls, const char* name)
{
    /* il2cpp_class_get_fields ile dolas */
    return nullptr;
}

static void resolve();
static void gather();
static void aim();
static void esp();
void esp_e15_frame(void);        /* src/esp_e15.cpp */
void esp_e15_device_reset(void); /* src/esp_e15.cpp: Reset hook bildirimi */
void esp_render(void);           /* src/esp_box.cpp: bbox 8 kose kutu */
void esp_resolve_exports(void);  /* src/esp_box.cpp: enjeksiyon sonrasi bir kez */
static void tick();
void cfg_load();
void cfg_save();

/* README ile ayni yol: C:\zula\cheat.ini (metin, key=value)
   Daha once goreli "zula.cfg" + binary dump idi - README ile uyusmuyordu. */
static const char* CFG_PATH = "C:\\zula\\cheat.ini";

/* ================= tek seferlik teamOnly -> teamMode migasyonu =================
   ASCII-only: teamMode varsa teamOnly yok sayilir + satir silinir.
   teamMode yok + teamOnly varsa: teamOnly=1 -> teamMode=1 (dusman), 0 -> 0.
   Yazim oncesi cheat.ini.bak alinir; migrated=1 ile kilitlenir. */
static void cfg_migrate_team(void)
{
    std::ifstream in(CFG_PATH);
    if (!in) { cfg.teamMode = 1; return; }
    std::vector<std::string> lines;
    std::string line;
    bool hasMode = false, hasOnly = false, hasMig = false;
    int onlyVal = 0, modeVal = 1;
    while (std::getline(in, line)) {
        while (!line.empty() && line.back() == '\r') line.pop_back();
        size_t eq = line.find('=');
        if (eq != std::string::npos) {
            const std::string k = line.substr(0, eq);
            const std::string v = line.substr(eq + 1);
            if (k == "teamMode") {
                hasMode = true;
                std::istringstream is(v);
                is >> modeVal;
            } else if (k == "teamOnly") {
                hasOnly = true;
                int t = 0; std::istringstream is(v); is >> t;
                onlyVal = (t != 0) ? 1 : 0;
            } else if (k == "migrated") {
                int m = 0; std::istringstream is(v); is >> m;
                hasMig = (m == 1);
            }
        }
        lines.push_back(line);
    }
    in.close();

    int newMode = cfg.teamMode;
    bool needWrite = false;
    if (hasMode) {
        newMode = (modeVal >= 0 && modeVal <= 2) ? modeVal : 1;
        if (hasOnly || !hasMig) needWrite = true;
    } else if (hasOnly) {
        newMode = onlyVal ? 1 : 0;   /* eski "Sadece takim" = dusman filtresi */
        needWrite = true;
    } else {
        newMode = 1;
        needWrite = true;
    }
    cfg.teamMode = newMode;
    if (!needWrite) return;

    /* Yazim oncesi yedek: orijinal cheat.ini birebir kopyalanir. */
    bool bakOk = false;
    {
        std::ifstream src(CFG_PATH, std::ios::binary);
        std::ofstream bak("C:\\zula\\cheat.ini.bak", std::ios::binary | std::ios::trunc);
        if (src && bak) { bak << src.rdbuf(); bakOk = true; }
    }
    if (!bakOk) {
        Note("cfg migrate FAIL backup yazilamadi - atlandi");
        return;
    }

    /* Atomik yazim: gecici dosya + MoveFileEx replace. */
    const char* tmpPath = "C:\\zula\\cheat.ini.tmp";
    bool wroteMode = false;
    {
        std::ofstream out(tmpPath, std::ios::trunc);
        if (!out) { Note("cfg migrate FAIL tmp yazilamadi - atlandi"); return; }
        for (size_t i = 0; i < lines.size(); i++) {
            const std::string& l = lines[i];
            if (l.compare(0, 9, "teamOnly=") == 0 || l.compare(0, 9, "migrated=") == 0) continue;
            out << l << "\n";
            if (!wroteMode && l.compare(0, 4, "esp=") == 0) {
                out << "teamMode=" << newMode << "\n";
                wroteMode = true;
            }
        }
        if (!wroteMode) out << "teamMode=" << newMode << "\n";
        out << "migrated=1\n";
        out.close();
    }
    if (!MoveFileExA(tmpPath, CFG_PATH, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        Note("cfg migrate FAIL replace hata=%lu", (unsigned long)GetLastError());
        return;
    }
    if (hasOnly) Note("cfg migrated teamOnly=%d -> teamMode=%d", onlyVal, newMode);
    else if (hasMode) Note("cfg migrated teamMode=%d (migrated=1 yazildi)", newMode);
    else Note("cfg migrated teamOnly=yok -> teamMode=%d", newMode);
}

/* ---- hpBar anahtari: yalnizca offsets.ini hpOff dolu ise okunur/yazilir
   (cfg_load resolve'den once calisir; esp_hp_off() o an hazir olmayabilir) ---- */
static bool ini_hp_off_present(void)
{
    FILE* f = fopen("C:\\zula\\offsets.ini", "r");
    if (!f) return false;
    char line[256];
    bool ok = false;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "hpOff=", 6) == 0) {
            const char* v = line + 6;
            while (*v == ' ' || *v == '\t') v++;
            unsigned x = 0;
            if (sscanf(v, "%x", &x) == 1 && x != 0) ok = true;
            break;
        }
    }
    fclose(f);
    return ok;
}

/* ---- renk: ARGB hex (FFRRGGBB) <-> cfg float rgb ---- */
static int eb_v255(float v)
{
    int i = (int)(v * 255.f + 0.5f);
    if (i < 0) i = 0;
    if (i > 255) i = 255;
    return i;
}

static void rgb_to_argb(const float* c, char* out, size_t n)
{
    snprintf(out, n, "FF%02X%02X%02X", eb_v255(c[0]), eb_v255(c[1]), eb_v255(c[2]));
}

static bool argb_to_rgb(const std::string& s, float* c)
{
    std::string t = s;
    while (!t.empty() && (t.back() == '\r' || t.back() == '\n')) t.pop_back();
    unsigned v = 0;
    if (t.size() == 8) {                       /* ARGB */
        if (sscanf(t.c_str(), "%x", &v) != 1) return false;
        c[0] = (float)((v >> 16) & 0xFF) / 255.f;
        c[1] = (float)((v >> 8) & 0xFF) / 255.f;
        c[2] = (float)(v & 0xFF) / 255.f;
        return true;
    }
    if (t.size() == 6) {                       /* RGB */
        if (sscanf(t.c_str(), "%x", &v) != 1) return false;
        c[0] = (float)((v >> 16) & 0xFF) / 255.f;
        c[1] = (float)((v >> 8) & 0xFF) / 255.f;
        c[2] = (float)(v & 0xFF) / 255.f;
        return true;
    }
    return false;
}

void cfg_save()
{
    std::ofstream f(CFG_PATH, std::ios::trunc);
    if (!f) return;
    int tm = cfg.teamMode;
    if (tm < 0 || tm > 2) tm = 1;
    int asv = cfg.aimSmoothVal;
    if (asv < 1 || asv > 10) asv = 3;
    int th = (int)(cfg.thick + 0.5f);
    if (th < 1 || th > 3) th = 2;
    float fv = cfg.fov;
    if (fv < 1.f) fv = 1.f;
    if (fv > 30.f) fv = 30.f;
    char colT[16], colE[16];
    rgb_to_argb(cfg.colTeamC, colT, sizeof(colT));
    rgb_to_argb(cfg.colEnemy, colE, sizeof(colE));

    f << "esp="       << (cfg.esp       ? 1 : 0) << "\n"
      << "teamMode="  << tm << "\n"
      << "migrated=1\n"
      << "aim="       << (cfg.aim       ? 1 : 0) << "\n"
      << "aimSmooth=" << asv << "\n"
      << "aimPart="   << (cfg.aimPart ? 1 : 0) << "\n"
      << "aimKey="    << cfg.aimKey << "\n"
      << "aimMode="   << (cfg.aimMode ? 1 : 0) << "\n"
      << "fov="       << fv << "\n"
      << "noRecoil="  << (cfg.noRecoil  ? 1 : 0) << "\n"
      << "ammo="      << (cfg.ammo      ? 1 : 0) << "\n"
      << "speed="     << (cfg.speed     ? 1 : 0) << "\n"
      << "speedVal="  << cfg.speedVal << "\n"
      /* Gorsel: bbox kutu katmani */
      << "box="       << (cfg.box       ? 1 : 0) << "\n"
      << "name="      << (cfg.nm        ? 1 : 0) << "\n"
      << "dist="      << (cfg.dist      ? 1 : 0) << "\n"
      << "thick="     << th << "\n"
      << "colTeam="   << colT << "\n"
      << "colEnemy="  << colE << "\n"
      << "modelPrefix=" << cfg.modelPrefix << "\n";
    /* hpBar: yalnizca hpOff kanitlanmissa yazilir */
    if (ini_hp_off_present())
        f << "hpBar="  << (cfg.hpBar    ? 1 : 0) << "\n";
    f << "menuKey="  << cfg.menuKey   << "\n"
      << "mx="       << cfg.mx        << "\n"
      << "my="       << cfg.my        << "\n";
}

void cfg_load()
{
    cfg_migrate_team();   /* tek seferlik kilidi migration icinde tutar */
    std::ifstream f(CFG_PATH);
    if (!f) return;
    const bool hpOk = ini_hp_off_present();
    std::string line;
    while (std::getline(f, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        std::istringstream is(v);
        int t = 0;
        /* bool anahtarlar: tamlama == 1 olan her sey bool olarak okunur */
        if      (k == "esp")        { is >> t; cfg.esp = (t != 0); }
        else if (k == "teamOnly")   { /* legacy: migration sonrasi yok sayilir */ }
        else if (k == "aim")        { is >> t; cfg.aim = (t != 0); }
        else if (k == "noRecoil")   { is >> t; cfg.noRecoil = (t != 0); }
        else if (k == "ammo")       { is >> t; cfg.ammo = (t != 0); }
        else if (k == "speed")      { is >> t; cfg.speed = (t != 0); }
        else if (k == "box")        { is >> t; cfg.box = (t != 0); }
        else if (k == "name")       { is >> t; cfg.nm = (t != 0); }
        else if (k == "dist")       { is >> t; cfg.dist = (t != 0); }
        else if (k == "hpBar")      { if (hpOk) { is >> t; cfg.hpBar = (t != 0); } }
        /* sayisal anahtarlar */
        else if (k == "teamMode")   { is >> cfg.teamMode; }
        else if (k == "aimSmooth")  {
            /* 1..10; eski bool degeri 0 -> 1 (kapat) olarak tasinir */
            is >> t;
            if (t <= 0) t = 1;
            if (t > 10) t = 10;
            cfg.aimSmoothVal = t;
        }
        else if (k == "aimPart")    { is >> t; cfg.aimPart = (t != 0) ? 1 : 0; }
        else if (k == "aimKey")     { is >> cfg.aimKey; }
        else if (k == "aimMode")    { is >> t; cfg.aimMode = (t != 0) ? 1 : 0; }
        else if (k == "fov")        { is >> cfg.fov; }
        else if (k == "speedVal")   { is >> cfg.speedVal; }
        else if (k == "thick")      {
            is >> t;
            if (t < 1) t = 1;
            if (t > 3) t = 3;
            cfg.thick = (float)t;
        }
        else if (k == "colTeam")    { argb_to_rgb(v, cfg.colTeamC); }
        else if (k == "colEnemy")   { argb_to_rgb(v, cfg.colEnemy); }
        else if (k == "modelPrefix") {
            std::string c = v;
            while (!c.empty() && (c.back() == '\r' || c.back() == '\n')) c.pop_back();
            if (!c.empty() && c.size() < sizeof(cfg.modelPrefix))
                strncpy(cfg.modelPrefix, c.c_str(), sizeof(cfg.modelPrefix) - 1);
            cfg.modelPrefix[sizeof(cfg.modelPrefix) - 1] = 0;
        }
        else if (k == "menuKey")    { is >> cfg.menuKey; }
        else if (k == "mx")         { is >> cfg.mx; }
        else if (k == "my")         { is >> cfg.my; }
        /* bilinmeyen anahtarlar (il2cpp/cozucu/phase/debug/...) sessizce yok sayilir */
    }
    if (cfg.teamMode < 0 || cfg.teamMode > 2) cfg.teamMode = 1;
    if (cfg.aimSmoothVal < 1 || cfg.aimSmoothVal > 10) cfg.aimSmoothVal = 3;
    if (cfg.aimPart < 0 || cfg.aimPart > 1) cfg.aimPart = 0;
    if (cfg.aimMode < 0 || cfg.aimMode > 1) cfg.aimMode = 1;
    if (cfg.thick < 1.f || cfg.thick > 3.f) cfg.thick = 2.f;
    if (cfg.fov < 1.f) cfg.fov = 1.f;
    if (cfg.fov > 30.f) cfg.fov = 30.f;
    if (cfg.speedVal < 1.f) cfg.speedVal = 1.f;
    if (cfg.speedVal > 5.f) cfg.speedVal = 5.f;
    if (cfg.menuKey <= 0 || cfg.menuKey > 0xFE) cfg.menuKey = VK_INSERT;
    if (cfg.aimKey  <= 0 || cfg.aimKey  > 0xFE) cfg.aimKey = VK_RBUTTON;
}

/* ===================== resolve() =====================
   Spec: "sigin ama gercek" - 1 sinif, 5 alan, 1 liste.
   Ana yol : C:\zula\offsets.ini
             ilk satir: ver=<GameAssembly.dll boyutu>_<ilk 8 bayt CRC32>
             sonrasi : key=value (speed/recoil/ammo/team/health/list, hex)
   Yedek  : Assembly-CSharp icinde yapisa tarama - MonoBehaviour
             soyundan gelen en yuksek skorlu TEK aday; ilk 3 aday loglanir.
   Yasaklar(spec): imza ile il2cpp fonksiyonu aramak YOK,
             alan basina runtime_invoke YOK, surum icin sabit offset YOK,
             tick icerisinden cagri YOK (sadece menu butonu + enjeksiyon 1 kez). */

static const char* OFFS_INI = "C:\\zula\\offsets.ini";

/* ilk 8 bayt CRC32 (tablosuz, kucuk) */
static unsigned crc32_8(const unsigned char* p, unsigned n)
{
    unsigned c = 0xFFFFFFFFu;
    for (unsigned i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

/* surum anahtari: "<GameAssembly.dll boyutu>_<ilk 8 bayt CRC>" */
static bool ga_version(char* out, unsigned cap)
{
    WCHAR path[MAX_PATH] = {};
    if (!g_ga || !GetModuleFileNameW(g_ga, path, MAX_PATH)) return false;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz = {};
    GetFileSizeEx(h, &sz);
    unsigned char b[8] = {};
    DWORD rd = 0;
    BOOL ok = ReadFile(h, b, 8, &rd, NULL);
    CloseHandle(h);
    if (!ok || rd != 8) return false;
    sprintf_s(out, cap, "%llu_%08X", (unsigned long long)sz.QuadPart, crc32_8(b, 8));
    return true;
}

static std::string lc(const char* s)
{
    std::string r = s ? s : "";
    for (auto& c : r) if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    return r;
}

/* kullanici adrese guvenli okuma (kendi surecimiz) */
static bool vok(const void* p, size_t n)
{
    if (!p) return false;
    MEMORY_BASIC_INFORMATION m = {};
    if (!VirtualQuery(p, &m, sizeof(m))) return false;
    if (m.State != MEM_COMMIT) return false;
    if (m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    return (uintptr_t)p + n <= (uintptr_t)m.BaseAddress + m.RegionSize;
}

/* 6 slot: 5 alan + 1 liste */
static const char* const SLOT_TOK[6][3] = {
    { "speed",     "movespeed",  "runspeed" },   /* hiz */
    { "recoil",    "kick",       "spread"   },   /* geri tasma */
    { "ammo",      "bullet",     "magazine" },   /* mermi */
    { "team",      "teamid",     "teamno"   },   /* takim */
    { "health",    "hp",         "healthp"  },   /* can */
    { "players",   "playerlist", "list"     },   /* liste */
};

/* sinif alanlarini tara: kac slot doluyor? out[] = slot basina offset */
static int score_cls(void* cls, uintptr_t* out)
{
    for (int i = 0; i < 6; i++) out[i] = 0;
    if (!cls || !p_fields || !p_fName || !p_fOff) return 0;

    int got = 0;
    void* it = nullptr;
    while (void* f = p_fields(cls, &it)) {
        const char* nm = p_fName(f);
        if (!nm) continue;
        std::string n = lc(nm);
        for (int s = 0; s < 6; s++) {
            if (out[s]) continue;
            for (int t = 0; t < 3; t++) {
                const char* tk = SLOT_TOK[s][t];
                if (!tk) continue;
                /* kisa token sadece birebir (hp "shop" ile eslesmesin) */
                bool hit = (strlen(tk) <= 3) ? (n == tk)
                                             : (n.find(tk) != std::string::npos);
                if (hit) { out[s] = (uintptr_t)p_fOff(f); got++; break; }
            }
        }
    }
    return got;
}

/* MonoBehaviour soyunden geliyorsa +2 */
static int mb_bonus(void* cls)
{
    if (!p_parent || !p_tname) return 0;
    for (int i = 0; i < 6 && cls; i++) {
        const char* n = p_tname(cls);
        if (n && !strcmp(n, "MonoBehaviour")) return 2;
        cls = p_parent(cls);
    }
    return 0;
}

/* yapisa yedek: Assembly-CSharp -> en yuksek skorlu TEK aday */
static bool resolve_structural()
{
    if (!p_clsCnt || !p_clsAt || !p_imgName || !p_fields) {
        Note("[-] yapisa tarama icin exportlar eksik");
        return false;
    }

    std::vector<void*> imgs;
    for (void* img : g_images) {
        const char* n = p_imgName(img);
        if (n && lc(n).find("assembly-csharp") != std::string::npos)
            imgs.push_back(img);
    }
    if (imgs.empty()) { Note("[-] Assembly-CSharp image yok"); return false; }

    struct Cand { void* cls; int score; std::string name; };
    std::vector<Cand> top;

    for (void* img : imgs) {
        size_t n = p_clsCnt(img);
        for (size_t i = 0; i < n; i++) {
            void* cls = p_clsAt(img, i);
            if (!cls) continue;
            uintptr_t off[6];
            int sc = score_cls(cls, off);
            if (sc < 3) continue;                 /* yarim aday alinmaz */
            sc += mb_bonus(cls);
            Cand c;
            c.cls = cls;
            c.score = sc;
            c.name = (p_tname && p_tname(cls)) ? p_tname(cls) : "?";
            top.push_back(c);
        }
    }
    if (top.empty()) { Note("[-] aday sinif bulunamadi (skor<3)"); return false; }

    std::partial_sort(top.begin(), top.begin() + (top.size() < 3 ? top.size() : 3),
                      top.end(), [](const Cand& a, const Cand& b) {
                          return a.score > b.score;
                      });
    size_t ntop = top.size() < 3 ? top.size() : 3;
    for (size_t i = 0; i < ntop; i++)
        Note("[*] aday #%u: %s skor=%d", (unsigned)(i + 1), top[i].name.c_str(), top[i].score);

    /* TEK aday: en yuksek skorlu */
    uintptr_t off[6];
    int sc = score_cls(top[0].cls, off);
    if (sc < 3) { Note("[-] en iyi aday da zayif"); return false; }

    g_off.speed  = off[0];
    g_off.recoil = off[1];
    g_off.ammo   = off[2];
    g_off.team   = off[3];
    g_off.health = off[4];
    g_off.list   = off[5];
    g_off.cls    = top[0].cls;

    /* liste field objesi (static okuma icin) - ilk bulunan liste alani */
    if (g_off.list && p_fields && p_fName) {
        void* it = nullptr;
        while (void* f = p_fields(top[0].cls, &it)) {
            const char* nm = p_fName(f);
            if (!nm) continue;
            std::string n = lc(nm);
            if (n.find("players") != std::string::npos ||
                n.find("playerlist") != std::string::npos || n == "list") {
                g_off.listField = f;
                break;
            }
        }
    }

    Note("[+] tek aday: %s (speed=%p recoil=%p ammo=%p team=%p health=%p list=%p)",
         top[0].name.c_str(), (void*)g_off.speed, (void*)g_off.recoil,
         (void*)g_off.ammo, (void*)g_off.team, (void*)g_off.health, (void*)g_off.list);
    return true;
}

static void resolve()
{
    g_off = Offs{};
    g_local = nullptr;

    /* --- ana yol: offsets.ini (surum anahtari eslesmeli) --- */
    char ver[64] = {};
    bool iniOk = false;
    if (ga_version(ver, sizeof(ver))) {
        std::ifstream f(OFFS_INI);
        if (f) {
            std::string line;
            if (std::getline(f, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.rfind("ver=", 0) == 0 && line.substr(4) == ver) {
                    struct { const char* k; uintptr_t* d; } mp[] = {
                        {"speed", &g_off.speed},   {"recoil", &g_off.recoil},
                        {"ammo",  &g_off.ammo},    {"team",   &g_off.team},
                        {"health",&g_off.health},  {"list",   &g_off.list},
                    };
                    int filled = 0;
                    while (std::getline(f, line)) {
                        if (!line.empty() && line.back() == '\r') line.pop_back();
                        if (line.empty() || line[0] == '#') continue;
                        size_t eq = line.find('=');
                        if (eq == std::string::npos) continue;
                        std::string k = line.substr(0, eq);
                        for (auto& m : mp)
                            if (k == m.k) {
                                *m.d = (uintptr_t)strtoull(line.c_str() + eq + 1, nullptr, 0);
                                filled++;
                            }
                    }
                    iniOk = filled > 0;
                }
            }
        }
    }

    if (iniOk) {
        g_off.fromIni = true;
        Note("[+] offsets.ini eslesti (ver=%s)", ver);
        return;
    }

    /* --- yedek: yapisa cozum --- */
    Note("[-] offset seti eski, yapisal cozum");
    if (resolve_structural())
        Note("[+] yapisa cozum tamam (1 sinif/5 alan/1 liste)");
    else
        Note("[-] yapisa cozum de basarisiz (menu acilir, oznitelikler kapali)");
}

/* oyuncu listesi (1 liste): statik deger ya da g_local+off -> dizi.
   Il2CppArray 32-bit: obj(8) + bounds(4) + max_length(+0x0C) + veri(+0x10).
   List<T> ise: obj(8) + _items(+0x08) -> tekrar dizi gibi okunur. */
static void gather()
{
    static bool logged = false;
    g_players.clear();
    g_entN = 0;                        /* ctl halkasi: entityCount */
    if (!g_ready || !g_off.list) return;

    void* arr = nullptr;
    if (g_off.listField && p_fStat) {
        p_fStat(g_off.listField, &arr);              /* statik liste */
    } else if (g_local) {
        void* slot = (char*)g_local + g_off.list;    /* instance alan */
        if (vok(slot, sizeof(void*))) arr = *(void**)slot;
    }
    if (!vok(arr, 0x10)) return;

    unsigned len = *(unsigned*)((char*)arr + 0x0C);
    const void* data = (char*)arr + 0x10;
    if (!len || len > 512 || !vok(data, (size_t)len * sizeof(void*))) {
        /* List<T> yorumu: _items (+0x08) -> dizi */
        void* items = *(void**)((char*)arr + 0x08);
        if (!vok(items, 0x10)) return;
        len = *(unsigned*)((char*)items + 0x0C);
        data = (char*)items + 0x10;
        if (!len || len > 512 || !vok(data, (size_t)len * sizeof(void*))) return;
    }

    void** els = (void**)data;
    for (unsigned i = 0; i < len; i++)
        if (vok(els[i], sizeof(void*))) g_players.push_back(els[i]);
    g_entN = (unsigned)g_players.size();   /* ctl halkasi: entityCount */

    if (!logged) {
        logged = true;
        Note("[+] liste: %u ogelik, %llu gecerli", len, (unsigned long long)g_players.size());
    }
}

static void speed()
{
    if (!g_off.speed || !g_local) return;
    float v = cfg.speed ? cfg.speedVal : 1.f;
    *(float*)((char*)g_local + g_off.speed) = v;
}

static void no_recoil()
{
    if (!g_off.recoil || !g_local) return;
    *(float*)((char*)g_local + g_off.recoil) = 0.f;
}

static void ammo_fix()
{
    if (!g_off.ammo || !g_local) return;
    *(int*)((char*)g_local + g_off.ammo) = 999;
}

static void aim()
{
    if (!g_ready || !g_local) return;
}

static void esp()
{
    if (!g_ready) return;

    ImDrawList* d = ImGui::GetBackgroundDrawList();
    ImVec2 ds = ImGui::GetIO().DisplaySize;
    std::lock_guard<std::mutex> lk(g_pm);

    Cam cam{};
    cam.pos = { 0.f, 0.f, 0.f };

    for (void* p : g_players) {
        V3 head{ 0.f, 0.f, 0.f };
        ImVec2 s{};
        if (!w2s(cam, head, s)) continue;
        d->AddCircle(s, 4.f, IM_COL32(0, 255, 0, 255));
    }
    (void)ds;
}

/* ================= BOLUM 3: moduller =================
   Her modul Off'ta alan bekler. Alan cozulmemisse modul listelenir,
   "offset yok" yazar (hicbiri GIZLENMEZ - kabul 4). */
bool off_ok(const char* alan)
{
    if (!strcmp(alan, "speed"))  return g_off.speed  != 0;
    if (!strcmp(alan, "recoil")) return g_off.recoil != 0;
    if (!strcmp(alan, "ammo"))   return g_off.ammo   != 0;
    if (!strcmp(alan, "team"))   return g_off.team   != 0;
    if (!strcmp(alan, "health")) return g_off.health != 0;
    if (!strcmp(alan, "list"))   return g_off.list   != 0;
    return true;   /* Sistem modulu offset beklemez */
}
int mod_ready_count()
{
    bool g = off_ok("list") && off_ok("health") && off_ok("team");
    bool n = off_ok("team") && off_ok("health");
    bool o = off_ok("speed") && off_ok("ammo") && off_ok("recoil") && off_ok("health");
    return (g ? 1 : 0) + (n ? 1 : 0) + (o ? 1 : 0) + 1;   /* +Sistem: her zaman hazir */
}

static void tick()
{
    gather();
    if (cfg.speed) speed();
    if (cfg.noRecoil) no_recoil();
    if (cfg.ammo) ammo_fix();
    if (cfg.aim) aim();
}

static LRESULT __stdcall hk_proc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    /* INSERT artik hotkey thread'de (GetAsyncKeyState) - WM_KEYDOWN odakli
       pencereye gittigi icin konsol/launcher ondeyken calismiyordu.
       ESC de ayni thread'de (g_toggle = -1). Burada ikisi de YOK. */

    /* IMLEC: menu acikken OS imleci ASLA gorunmesin. WM_SETCURSOR'da
       varsayilan pencere isleyicisi sinif imlecini geri koyar; tiklama/
       aktivasyonda "ikinci imlec" gibi gorunen sey budur. Burada yutulur
       ve imlec NULL'a cekilir -> tek imlec: ImGui yazilim imleci. */
    if (g_open && msg == WM_SETCURSOR) {
        if (g_oSetCursor) g_oSetCursor(NULL); else ::SetCursor(NULL);
        return 0;
    }

    if (g_open && ImGui_ImplWin32_WndProcHandler(h, msg, w, l)) return 0;

    /* menu acikken oyunun girdisi YUTULUR:
       WM_INPUT     - raw input kamerayi oynatmasin
       WM_MOUSEMOVE - imlec kaydini oyun gormesin
       L/R BUTTON   - tiklama oyuna gitmesin (silah atmasin) */
    if (g_open) {
        switch (msg) {
        case WM_INPUT: case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN: case WM_LBUTTONUP:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP:
            return 0;
        }
    }

    return CallWindowProcW(g_origProc, h, msg, w, l);
}

/* Girdiyi odaktan bagimsiz besle: SetForegroundWindow'a GUVENME.
   ImGui koordinatlari pencere ISTEMCISINE gorelildir -> ScreenToClient sart.
   SANAL IMLEC: imlec her karede pencere merkezine geri cekilir (oyunun
   merkeze cekmesi emilir); yapilan HAREKET delta olarak g_vcur'e birikir. */
static void feed_input()
{
    if (!g_wnd || !g_open) return;
    RECT rc;
    if (!GetClientRect(g_wnd, &rc)) return;
    const float cw = (float)(rc.right - rc.left);
    const float ch = (float)(rc.bottom - rc.top);
    const float cx = cw * 0.5f, cy = ch * 0.5f;
    static POINT s_prev{ 0, 0 };
    static bool  s_prevInit = false;
    if (!g_vcurInit) {
        g_vcur = ImVec2(cx, cy);
        g_vcurInit = true;
        s_prevInit = false;
        g_vcurLogUntil = GetTickCount64() + 2000;   /* 2 sn hov kaniti */
    }

    /* fiziksel imlec oyun alaninda kalsin (delta gercek) */
    POINT tl{ rc.left, rc.top }, br{ rc.right, rc.bottom };
    ClientToScreen(g_wnd, &tl); ClientToScreen(g_wnd, &br);
    RECT scr{ tl.x, tl.y, br.x, br.y };
    if (g_oClip) g_oClip(&scr); else ClipCursor(&scr);

    POINT p;
    if (GetCursorPos(&p) && ScreenToClient(g_wnd, &p)) {
        if (!s_prevInit) { s_prev = p; s_prevInit = true; }
        float dx = (float)p.x - (float)s_prev.x;
        float dy = (float)p.y - (float)s_prev.y;
        if (dx > 150.f || dx < -150.f || dy > 150.f || dy < -150.f) { dx = 0.f; dy = 0.f; }

        g_vcur.x += dx; if (g_vcur.x < 0.f) g_vcur.x = 0.f; else if (g_vcur.x > cw) g_vcur.x = cw;
        g_vcur.y += dy; if (g_vcur.y < 0.f) g_vcur.y = 0.f; else if (g_vcur.y > ch) g_vcur.y = ch;

        /* sadece kenara 40px kalinca merkeze cek */
        const LONG edge = 40;
        const bool nearEdge = (p.x < edge || p.y < edge ||
                               p.x > (LONG)cw - edge || p.y > (LONG)ch - edge);
        if (nearEdge) {
            POINT cpt{ (LONG)cx, (LONG)cy };
            POINT scrC = cpt;
            ClientToScreen(g_wnd, &scrC);
            if (g_oSetPos) g_oSetPos(scrC.x, scrC.y); else SetCursorPos(scrC.x, scrC.y);
            s_prev = cpt;
        } else {
            s_prev = p;
        }
    }

    ImGuiIO& io = ImGui::GetIO();
    io.MouseDrawCursor = true;
    io.AddMousePosEvent(g_vcur.x, g_vcur.y);
    io.AddMouseButtonEvent(0, (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
    io.AddMouseButtonEvent(1, (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0);

    if (GetTickCount64() < g_vcurLogUntil)
        NoteLim("[i] mp=%.0f,%.0f hov=%d", g_vcur.x, g_vcur.y,
                ImGui::IsAnyItemHovered() ? 1 : 0);
}

/* hotkey thread istegini render thread'inde uygula (user32 hook'lari +
   cfg_save tek thread'de kalsin). hk_Present9 her karede cagirir. */
static void hotkey_apply()
{
    int t = g_toggle;
    if (!t) return;
    g_toggle = 0;

    bool want = (t > 0);
    if (want == (bool)g_open) return;
    g_open = want;
    if (g_open) menu_open_side(); else menu_close_side();
    cfg_save();
}

/* --- DX9 hook zinciri (kopya vtable) ---
   Cihazin .text'ine dokunulmaz: yalnizca nesnenin ilk isaretcisi kendi
   kopyamiza cevrilir. Indeksler d3d9.h'den sayildi:
   IDirect3D9::CreateDevice = 16, device: Reset = 16, Present = 17,
   EndScene = 42. */

static HRESULT __stdcall hk_Reset9(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp)
{
    esp_e15_device_reset();   /* sayac + kayip karesinde cizim atlama (esp_e15.cpp) */
    if (g_imInit) ImGui_ImplDX9_InvalidateDeviceObjects();
    HRESULT hr = g_origReset9(dev, pp);
    if (SUCCEEDED(hr) && g_imInit) ImGui_ImplDX9_CreateDeviceObjects();
    return hr;
}

/* Hook calisiyor mu kaniti: her 120 karede bir loga yaz.
   Sayaclar ARTMIYORSA Present hiç tetiklenmiyor (asıl bug bu). */
static volatile long g_frames = 0;

/* D0.5a: paylasimli sayac (iki DLL map'li ise her ikisi de ayni sayaci artirir) */
static HANDLE g_d05MapH = NULL;
static volatile LONG* g_d05Shared = NULL;
static uintptr_t g_d05DllBase = 0;     /* D05: DLL tabani - cift-map tespiti */
static LONG g_d05LocalFrames = 0;
static LONG g_d05BaseShared = -1;
static ULONGLONG g_d05StartMs = 0;
static bool g_d05aLogged = false;
static bool g_d05bLogged = false;
static bool g_d05cLogged = false;
static bool g_d0c5done = false;
static bool g_d05cv3done = false;
static bool g_d05ddone = false;
static bool g_d05edone = false;
static bool g_d05fdone = false;
static bool g_d05gdone = false;
static float g_d05ArtisRaw = -1.0f;
static bool g_d05ArtisOk = false;
static char g_d05Build[32] = {0};
/* D05b secilen referans (D05c icin) */
static uint32_t g_d05_mePtr = 0;
static uint32_t g_d05_camPtr = 0;
static int      g_d05_meOfs = -1;   /* secilen offset (bayt) */
static int      g_d05_camOfs = -1;
static float    g_d05_meRef[3] = {0,0,0};
static float    g_d05_camRef[3] = {0,0,0};
static bool     g_d05_meRefOk = false;
static bool     g_d05_camRefOk = false;

/* fps olcumu (kanit): mod degisince 10 sn BEKLE (menu acilis/oyun
   yuklemesi temizlensin), sonra 10 sn'lik sabit pencerede olcu.
   Aralik degil MINIMUM raporlanir. GetTickCount64 tabanli. */
static ULONGLONG g_fpsT0 = 0;
static ULONGLONG g_fpsLast = 0;
static int       g_fpsMode = -1;
static int       g_fpsPhase = 0;       /* 0 = bekleme, 1 = olcum */
static long      g_fpsN = 0;
static double    g_fpsMin = 0.0;
static double    g_fpsSum = 0.0;

static void fazb_tick(); /* forward */
static void fazd_tick(); /* forward */
static void fazd05_tick(); /* forward */
static void fazd1_measure(); /* D1: kutu geometrisi olcumu (salt okuma) */
static void d1d2d3_draw();   /* D2/D3: F tusu, cizim + suzge */

static HRESULT __stdcall hk_Present9(IDirect3DDevice9* dev, const RECT* src, const RECT* dst,
                                     HWND wnd, const RGNDATA* dirty)
{
    long f = ++g_frames;
    if (!g_d05Build[0]) _snprintf_s(g_d05Build, sizeof(g_d05Build), _TRUNCATE, "%s %s", __DATE__, __TIME__);
    if (!g_d05Shared) {
        g_d05MapH = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 64, "Local\\zula_d05a_ctr");
        DWORD _d05err = GetLastError();
        if (g_d05MapH) g_d05Shared = (volatile LONG*)MapViewOfFile(g_d05MapH, FILE_MAP_ALL_ACCESS, 0, 0, 64);
        if (g_d05Shared && _d05err != ERROR_ALREADY_EXISTS) InterlockedExchange((volatile LONG*)g_d05Shared, 0);
    }
    if (f == 1 && g_d05Shared) {
        /* Bayat shared deger kalmasin: enjeksiyon aninda sifirla. */
        InterlockedExchange(g_d05Shared, 0);
        Note("[D05a][build %s] sayac sifirlandi frame=%ld base=0x%p",
             g_d05Build[0] ? g_d05Build : "?", f, (void*)g_d05DllBase);
    }
    g_d05LocalFrames++;
    if (g_d05Shared) InterlockedIncrement(g_d05Shared);   /* D05a: cift-enjeksiyon sayaci (1.00 = tek ornek) */
    if ((f % 120) == 0) NoteLim("[*] present %ld", f);

    /* [fps] penceresi: mod degisince 10 sn bekleme + 10 sn olcum */
    {
        const int mode = g_open ? 1 : 0;
        const ULONGLONG now = GetTickCount64();
        if (mode != g_fpsMode) {
            g_fpsMode = mode;
            g_fpsPhase = 0;                    /* 10 sn bekle */
            g_fpsT0 = now;
            g_fpsN = 0; g_fpsMin = 0.0; g_fpsSum = 0.0;
            g_fpsLast = now;
        } else if (g_fpsPhase == 0) {
            if (now - g_fpsT0 >= 10000) {      /* bekleme bitti -> olcum */
                g_fpsPhase = 1;
                g_fpsT0 = now;
                g_fpsLast = now;
                g_fpsN = 0; g_fpsMin = 0.0; g_fpsSum = 0.0;
            }
        } else {
            const double dt = (double)(now - g_fpsLast);
            g_fpsLast = now;
            if (dt > 0.0 && dt < 5000.0) {     /* tek kare hitch'i ortalamaya yazma */
                const double fr = 1000.0 / dt;
                if (g_fpsN == 0 || fr < g_fpsMin) g_fpsMin = fr;
                g_fpsSum += fr;
                g_fpsN++;
            }
            if (now - g_fpsT0 >= 10000 && g_fpsN > 0) {
                Note("[fps] menu=%d MIN=%.1f ORT=%.1f (%ld kare/10 sn S=%.2f)",
                     g_open ? 1 : 0, g_fpsMin, g_fpsSum / (double)g_fpsN,
                     g_fpsN, ui::S);
                g_fpsPhase = 0;                /* yeniden 10 sn bekle */
                g_fpsT0 = now;
                g_fpsN = 0; g_fpsMin = 0.0; g_fpsSum = 0.0;
            }
        }
    }

    if (!g_imInit) {
        g_dev9 = dev;

        /* pencere: GetCreationParameters -> hFocusWindow */
        D3DDEVICE_CREATION_PARAMETERS cp{};
        if (SUCCEEDED(dev->GetCreationParameters(&cp)) && cp.hFocusWindow) g_wnd = cp.hFocusWindow;
        if (!g_wnd) g_wnd = wnd;

        if (g_wnd)
            g_origProc = (WNDPROC)SetWindowLongPtrA(g_wnd, GWLP_WNDPROC, (LONG_PTR)hk_proc);

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        /* NoMouseCursorChange YOK: ImGui imleci kendi yonetir (menu acikken
           oyun ShowCursor'i emdigimiz icin imleci acikta tutan budur). */
        ui::ui_init();          /* font + stil (CreateContext'ten hemen sonra) */
        hook_user32();            /* Bolum 1: SetCursorPos/ClipCursor/ShowCursor */
        ImGui_ImplWin32_Init(g_wnd);
        ImGui_ImplDX9_Init(dev);
        g_pid = GetCurrentProcessId();
        g_imInit = true;
        /* INSERT thread: WM_KEYDOWN odakli pencereye gittigi icin konsol
           ondeyken olmuyordu; GetAsyncKeyState global okunur. */
        g_hkThread = CreateThread(NULL, 0, hotkey_thread, NULL, 0, NULL);
        Note("[hotkey] INSERT thread %s", g_hkThread ? "aktif" : "OLUSTURULAMADI");
        Note("[dx9] ImGui hazir - oyunun Present'i yakalandi");
        /* OTOMATIK MENU: enjeksiyonla gelindi -> menu oyunun icinde ACIK
           gelsin (INSERT kapatir). cfg'ye yazilmaz, tercih bozulmaz. */
        if (!g_open) {
            g_open = true;
            menu_open_side();
            Note("[+] menu otomatik acildi (INSERT kapatir)");
        }
    }

    hotkey_apply();              /* thread istegini bu karede uygula */
    if (g_open) tick();
    fazd05_tick();               /* FAZ D0.5: cift-map + me/cam dump (okuma/log) */
    fazd_tick();                 /* FAZ D0: projeksiyon dogruluk kapisi */

    ImGui_ImplDX9_NewFrame();
    ImGui_ImplWin32_NewFrame();
    if (g_open) feed_input();     /* odaktan bagimsiz girdi (SetForegroundWindow'a guvenme) */
    ImGui::NewFrame();
    esp_render();                /* bbox 8 kose kutu (ONCE: yazilar ustte kalsin) */
    esp_e15_frame();             /* ent_next kaynakli ESP (dizi/E1/E2 devre disi) */
    ui::ui_show();                /* ZULA UI v1 (watermark YOK) */
    ImGui::Render();
    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());

    return g_origPresent9(dev, src, dst, wnd, dirty);
}

/* ================= FAZ A: DirectInput izolasyonu =================
   Geç enjeksiyonda oyun DI cihazini coktan yaratmis olabilir; bu yuzden
   DirectInput8Create hook'u tek basina gec kalir. Cozum: KENDI sahte
   cihazimizi yaratip vtable slot 9/10 adreslerini okuruz. O adresler
   dinput8.dll .text icindeki gercek fonksiyonlardir; MinHook ile .text'i
   yamalayinca oyunun mevcut cihazi da etkilenir (vtable'a DOKUNULMAZ). */
typedef HRESULT (WINAPI   *PFN_DI8CREATE)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
typedef HRESULT (__stdcall *PFN_DGS)(void*, DWORD, LPVOID);
typedef HRESULT (__stdcall *PFN_DGD)(void*, DWORD, LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);
static PFN_DGS  g_oDGS = nullptr;
static PFN_DGD  g_oDGD = nullptr;
static void*    g_dgsT = nullptr;
static void*    g_dgdT = nullptr;
static bool     g_diHooked = false;
static IDirectInput8*       g_di8Dummy = nullptr;
static IDirectInputDevice8* g_diDevDummy = nullptr;

static HRESULT __stdcall hk_GetDeviceStateA(void* self, DWORD cb, LPVOID data)
{
    HRESULT hr = g_oDGS(self, cb, data);
    if (SUCCEEDED(hr) && g_open && data && cb) {
        if (cb == sizeof(DIMOUSESTATE) || cb == sizeof(DIMOUSESTATE2)) {
            DIMOUSESTATE2* m = (DIMOUSESTATE2*)data;
            m->lX = m->lY = m->lZ = 0;
            for (int i = 0; i < 8; ++i) m->rgbButtons[i] = 0;
        } else if (cb >= 256) {
            memset(data, 0, 256); /* klavye */
        }
    }
    return hr;
}
static HRESULT __stdcall hk_GetDeviceDataA(void* self, DWORD cbObj,
                                           LPDIDEVICEOBJECTDATA d, LPDWORD n, DWORD flags)
{
    HRESULT hr = g_oDGD(self, cbObj, d, n, flags);
    if (SUCCEEDED(hr) && g_open && d && n && *n && cbObj >= sizeof(DIDEVICEOBJECTDATA)) {
        memset(d, 0, (size_t)cbObj * (*n));
        *n = 0;
    }
    return hr;
}

static void dinol_kur(void)
{
    if (g_diHooked) return;
    HMODULE m = GetModuleHandleA("dinput8.dll");
    if (!m) m = LoadLibraryA("dinput8.dll");
    if (!m) {
        Note("[A] DI dummy FAIL adim=1 hr=0x%08X (dinput8.dll yok)", (unsigned)GetLastError());
        Note("[A] DI KAPALI - kamera donecek");
        return;
    }

    auto pCreate = (PFN_DI8CREATE)GetProcAddress(m, "DirectInput8Create");
    if (!pCreate) {
        Note("[A] DI dummy FAIL adim=2 hr=0x%08X (DirectInput8Create export yok)", (unsigned)GetLastError());
        Note("[A] DI KAPALI - kamera donecek");
        return;
    }

    HINSTANCE hInst = GetModuleHandleA(NULL);
    HRESULT hr = pCreate(hInst, DIRECTINPUT_VERSION,
                         IID_IDirectInput8, (LPVOID*)&g_di8Dummy, NULL);
    if (FAILED(hr) || !g_di8Dummy) {
        Note("[A] DI dummy FAIL adim=3 hr=0x%08X (DirectInput8Create NULL hInst)", (unsigned)hr);
        /* fallback: acknex.dll hInstance */
        HINSTANCE hAx = (HINSTANCE)GetModuleHandleA("acknex.dll");
        if (hAx && hAx != hInst) {
            hr = pCreate(hAx, DIRECTINPUT_VERSION, IID_IDirectInput8, (LPVOID*)&g_di8Dummy, NULL);
            if (FAILED(hr) || !g_di8Dummy)
                Note("[A] DI dummy FAIL adim=3b hr=0x%08X (DirectInput8Create acknex hInst)", (unsigned)hr);
            else
                Note("[A] DI dummy DirectInput8Create acknex hInst ile basarili");
        }
    }
    if (FAILED(hr) || !g_di8Dummy) {
        Note("[A] DI KAPALI - kamera donecek");
        return;
    }

    hr = g_di8Dummy->CreateDevice(GUID_SysMouse, &g_diDevDummy, NULL);
    if (FAILED(hr) || !g_diDevDummy) {
        Note("[A] DI dummy FAIL adim=4 hr=0x%08X (CreateDevice SysMouse)", (unsigned)hr);
        /* fallback: klavye cihazı (vtable ayni dinput8.dll .text) */
        hr = g_di8Dummy->CreateDevice(GUID_SysKeyboard, &g_diDevDummy, NULL);
        if (FAILED(hr) || !g_diDevDummy) {
            Note("[A] DI dummy FAIL adim=4b hr=0x%08X (CreateDevice SysKeyboard)", (unsigned)hr);
            Note("[A] DI KAPALI - kamera donecek");
            return;
        }
        Note("[A] DI dummy SysKeyboard fallback basarili (vtable ayni)");
    }

    void** vt = *(void***)g_diDevDummy; /* vtable'a DOKUNULMAZ, sadece okunur */
    if (!vt || !vt[9] || !vt[10]) {
        Note("[A] DI dummy FAIL adim=5 hr=0x%08X (vtable okunamadi)", 0u);
        Note("[A] DI KAPALI - kamera donecek");
        return;
    }

    MH_STATUS s1 = MH_CreateHook(vt[9],  (LPVOID)hk_GetDeviceStateA, (LPVOID*)&g_oDGS);
    MH_STATUS s2 = MH_CreateHook(vt[10], (LPVOID)hk_GetDeviceDataA,  (LPVOID*)&g_oDGD);
    bool ok1 = (s1 == MH_OK || s1 == MH_ERROR_ALREADY_CREATED);
    bool ok2 = (s2 == MH_OK || s2 == MH_ERROR_ALREADY_CREATED);
    if (ok1) { MH_STATUS e = MH_EnableHook(vt[9]);  ok1 = (e == MH_OK || e == MH_ERROR_ENABLED); }
    if (ok2) { MH_STATUS e = MH_EnableHook(vt[10]); ok2 = (e == MH_OK || e == MH_ERROR_ENABLED); }
    if (ok1 && ok2) {
        g_dgsT = vt[9];
        g_dgdT = vt[10];
        g_diHooked = true;
        /* Dummy cihaz acik kalsin (Unacquire/Release yok) - .text pointer'lari gecerli kalsin. */
        Note("[A] DI dummy device slot9/10 yamalandi state=%p data=%p", vt[9], vt[10]);
    } else {
        Note("[A] DI dummy FAIL adim=6 hr=0x%08X (hook s1=%d s2=%d)", 0u, (int)s1, (int)s2);
        Note("[A] DI KAPALI - kamera donecek");
    }
}

static void dinol_kapat(void)
{
    if (g_dgsT) MH_DisableHook(g_dgsT);
    if (g_dgdT) MH_DisableHook(g_dgdT);
    g_dgsT = g_dgdT = nullptr;
    g_diHooked = false;
    if (g_diDevDummy) { g_diDevDummy->Release(); g_diDevDummy = nullptr; }
    if (g_di8Dummy)   { g_di8Dummy->Release();   g_di8Dummy = nullptr; }
}

static void hook_device(IDirect3DDevice9* dev)
{
    if (g_devHooked || !dev) return;

    void** vt = *(void***)dev;
    if (!vt || !vt[16] || !vt[17]) { Note("[-] dx9 device vtable okunamadi"); return; }

    if (g_dx9mode == 11) {
        /* Vtable isaretcisine DOKUNULMAZ (mod 10 bunu olduruyordu).
           Reset(16)/Present(17) asil kodlari (.text) MinHook ile yamalanir. */
        bool okR = false, okP = false;
        MH_STATUS s1 = MH_CreateHook(vt[16], hk_Reset9, (LPVOID*)&g_origReset9);
        if (s1 == MH_OK || s1 == MH_ERROR_ALREADY_CREATED)
            { MH_STATUS e = MH_EnableHook(vt[16]); okR = (e == MH_OK || e == MH_ERROR_ENABLED); }
        if (!okR) Note("[-] Reset .text hook kurulamadi tgt=%p rc=%d", vt[16], (int)s1);

        MH_STATUS s2 = MH_CreateHook(vt[17], hk_Present9, (LPVOID*)&g_origPresent9);
        if (s2 == MH_OK || s2 == MH_ERROR_ALREADY_CREATED)
            { MH_STATUS e = MH_EnableHook(vt[17]); okP = (e == MH_OK || e == MH_ERROR_ENABLED); }
        if (!okP) Note("[-] Present .text hook kurulamadi tgt=%p rc=%d", vt[17], (int)s2);

        if (okR && okP) {
            g_devHooked = true;
            Note("[dx9] device .text hook: Reset=%p Present=%p (vtable cevrilmedi)",
                 vt[16], vt[17]);
            Note("[D05a][build %s] d05 base=0x%p hook_frame=%ld (device .text)",
                 g_d05Build[0] ? g_d05Build : "?", (void*)g_d05DllBase, g_frames);
        }
        /* cleanup'ta kapatmak icin hedefleri sakla (yalnizca basarili olan) */
        if (okR) g_hookRT = vt[16];
        if (okP) g_hookPT = vt[17];
        return;
    }

    memcpy(g_vtDev, vt, sizeof(void*) * 64);     /* 64 slot, EndScene(42) dahil */
    g_origReset9   = (t_reset9)g_vtDev[16];
    g_origPresent9 = (t_present9)g_vtDev[17];
    g_vtDev[16] = (void*)hk_Reset9;
    g_vtDev[17] = (void*)hk_Present9;

    *(void**)dev = g_vtDev;                       /* isaretci cevrildi, .text'e dokunulmadi */
    g_devHooked = true;
    Note("[dx9] device vtable cevrildi (Reset=16 Present=17)");
    Note("[D05a][build %s] d05 base=0x%p hook_frame=%ld (vtable)",
         g_d05Build[0] ? g_d05Build : "?", (void*)g_d05DllBase, g_frames);
}


static bool init_dx9()
{
    /* FAZ 0: Direct3DCreate9 hook yolu devre disi.
       pd3ddev izleme thread'i dogrudan ENGINE_VARS+0xA9C okur ve
       hook_device()'i cihaz hazir olunca cagirir. Bu yol daha gec
       calisir (cihaz zaten kurulmus), hook'u kaciramaz. */
    Note("[dx9] init_dx9 devre disi - pd3ddev yolu aktif");
    return false;
}

static void cleanup()
{
    /* 0) Bayrak yazimlarini geri al (whMode != 0 ise) - hook'lardan once,
          render thread'i hala guvenli. */
    esp_e15_restore_all();

    /* 1) Once hook'lari kapat: hk_Present9/hk_Reset9 artik cagirilmasin.
       CreateDevice/Create9 yollari FAZ -1'de kaldirildi (tek yama: pd3ddev). */
    if (g_hookRT)    MH_DisableHook(g_hookRT);
    if (g_hookPT)    MH_DisableHook(g_hookPT);

    /* 2) Devam eden kareleri bekle: hk_Present9 hala ImGui/WndProc
          kullanabilir - kapatmadan once temiz kapanis (250 ms) */
    if (g_devHooked || g_imInit) Sleep(250);

    /* 3) WndProc geri ver */
    if (g_wnd && g_origProc) { SetWindowLongPtrA(g_wnd, GWLP_WNDPROC, (LONG_PTR)g_origProc); g_origProc = nullptr; }

    /* 4) ImGui'yi indir */
    if (g_imInit) {
        ImGui_ImplDX9_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        g_imInit = false;
    }
    g_dev9 = nullptr;
    g_devHooked = false;
    g_hookRT = nullptr;
    g_hookPT = nullptr;

    /* 5) DI hook'lari kapat, dummy cihazlari birak */
    dinol_kapat();

    /* 6) MinHook en son (tum detour'lar devre disi) */
    MH_Uninitialize();
}

/* ============ ASAMA 2: acknex entity taramasi (YALNIZCA LOG) ============
   Cizim kodu Asama 3'e kadar YOK. Anchor'lar docs/acknex_anchors.md (Asama 1):
     ENGINE_VARS = acknex_base + 0x251770 (0xAF4 bayt, .data, statik)
     camera EV+0x918 (RVA 0x252088) / me EV+0x928 / you EV+0x92C / player EV+0x9B4
     matView EV+0xA04 (RVA 0x252174) / matProj EV+0xA0C (RVA 0x25217C)
     liste basi = acknex_base + 0x273E80 (ENGINE_VARS DISINDA)
     next = +0x04, sinif = ilk dword'un ust bayti (ent_next: 0x04/0x05 = entity)
   KURAL: TAHMIN YOK - okunan deger oldugu gibi cheat.log'a yazilir;
   takim/slot/health/skill yorumu log okunarak sonradan yapilir. */

static bool sread(const void* p, void* out, size_t n)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (!p || !n) return false;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    uintptr_t b = (uintptr_t)mbi.BaseAddress;
    if ((uintptr_t)p < b || (uintptr_t)p + n > b + mbi.RegionSize) return false;
    memcpy(out, p, n);
    return true;
}

static uint32_t rd32(const void* p)
{
    uint32_t v = 0;
    sread(p, &v, 4);
    return v;
}

/* Aktif VIEW nesnesini cozer. base+0x27FFB8 (ActiveView) yalnizca
   render/projeksiyon sirasinda doludur, kare sonunda sifirlanir; bu yuzden
   bos okunan karelerde sirasiyla render_view (base+0x252090), kamera
   zinciri (base+0x252088 -> +4 next) ve son gecerli deger denenir.
   Donen her pointer hdr>>24 == 0x16 (VIEW) ile dogrulanir. */
static uint32_t g_lastViewAnchor = 0;

static uint32_t view_anchor_src(uint8_t* base, const char** outSrc)
{
    if (outSrc) *outSrc = "yok";
    if (!base) return 0;

    uint32_t v = rd32(base + 0x27FFB8);
    if (v && (rd32((const void*)(uintptr_t)v) >> 24) == 0x16) {
        g_lastViewAnchor = v;
        if (outSrc) *outSrc = "ActiveView";
        return v;
    }

    v = rd32(base + 0x252090);         /* render_view */
    if (v && (rd32((const void*)(uintptr_t)v) >> 24) == 0x16) {
        g_lastViewAnchor = v;
        if (outSrc) *outSrc = "render_view";
        return v;
    }

    uint32_t cam = rd32(base + 0x252088);  /* camera */
    if (cam) {
        v = rd32((const void*)(uintptr_t)(cam + 4));
        if (v && (rd32((const void*)(uintptr_t)v) >> 24) == 0x16) {
            g_lastViewAnchor = v;
            if (outSrc) *outSrc = "camera->next";
            return v;
        }
    }

    if (g_lastViewAnchor &&
        (rd32((const void*)(uintptr_t)g_lastViewAnchor) >> 24) == 0x16) {
        if (outSrc) *outSrc = "cache";
        return g_lastViewAnchor;
    }
    return 0;
}

static uint32_t view_anchor(uint8_t* base)
{
    return view_anchor_src(base, nullptr);
}

/* ================= FAZ B: kutuphane fonksiyon katmani (cizimsiz dogrulama) ================= */
struct Vec3 { float x, y, z; };
typedef void* (__cdecl *PFN_ent_next)(void*);
/* Disasm (acknex.dll 8.4.6.1): vec_for_ent(out, ent) -> out (2 arg, cdecl). */
typedef Vec3* (__cdecl *PFN_vec_for_ent)(Vec3* out, void* ent);
/* Disasm: vec_to_screen(out_or_vec, view, ?) wrapper -> 3 arg push ama export 2 arg kullaniyor;
   gercek: (VECTOR* v, VIEW* view) -> projects v in-place, returns v. */
typedef Vec3* (__cdecl *PFN_vec_to_screen)(Vec3* v, void* view);
typedef Vec3* (__cdecl *PFN_vec_to_angle)(Vec3* out, Vec3* in);

static PFN_ent_next      g_ent_next = nullptr;
static PFN_vec_for_ent   g_vec_for_ent = nullptr;
static PFN_vec_to_screen g_vec_to_screen = nullptr;
static PFN_vec_to_angle  g_vec_to_angle = nullptr;
static bool g_bResolved = false;
static bool g_bResolveFail = false;

static void fazb_resolve(void)
{
    if (g_bResolved || g_bResolveFail) return;
    HMODULE ax = GetModuleHandleA("acknex.dll");
    if (!ax) { Note("[-] lib yok (acknex.dll)"); return; }

    g_ent_next      = (PFN_ent_next)     GetProcAddress(ax, "ent_next");
    g_vec_for_ent   = (PFN_vec_for_ent)  GetProcAddress(ax, "vec_for_ent");
    g_vec_to_screen = (PFN_vec_to_screen)GetProcAddress(ax, "vec_to_screen");
    g_vec_to_angle  = (PFN_vec_to_angle) GetProcAddress(ax, "vec_to_angle");

    Note("[B] ent_next=%p",      (void*)g_ent_next);
    Note("[B] vec_for_ent=%p",   (void*)g_vec_for_ent);
    Note("[B] vec_to_screen=%p", (void*)g_vec_to_screen);
    Note("[B] vec_to_angle=%p",  (void*)g_vec_to_angle);

    if (!g_ent_next || !g_vec_for_ent || !g_vec_to_screen || !g_vec_to_angle) {
        const char* miss = !g_ent_next ? "ent_next"
                         : !g_vec_for_ent ? "vec_for_ent"
                         : !g_vec_to_screen ? "vec_to_screen" : "vec_to_angle";
        Note("GECEMEDIM B %s null", miss);
        g_bResolveFail = true;
        return;
    }
    g_bResolved = true;
}

static volatile LONG g_bStep = 0;

static void hex_dump(char* out, size_t outSz, const uint8_t* p, int n)
{
    static const char* H = "0123456789ABCDEF";
    size_t j = 0;
    for (int i = 0; i < n && j + 3 < outSz; i++) {
        out[j++] = H[(p[i] >> 4) & 0xF];
        out[j++] = H[p[i] & 0xF];
        if (i + 1 < n) out[j++] = ' ';
    }
    if (j < outSz) out[j] = 0; else out[outSz - 1] = 0;
}

static float rdflt(const void* p)
{
    float v = 0;
    sread(p, &v, 4);
    return v;
}

static bool is_finite_f(float v)
{
    uint32_t u = 0; memcpy(&u, &v, 4);
    uint32_t exp = (u >> 23) & 0xFF;
    return exp != 0xFF;
}

static void fazc_c0(void)
{
    static bool done = false;
    if (done) return;
    done = true;

    uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
    if (!base) { Note("[C0] lib yok"); return; }

    /* PE export dizini */
    uint32_t pe = rd32(base + 0x3C);
    uint32_t opt = pe + 24;
    uint16_t magic = 0; sread(base + opt, &magic, 2);
    if (magic != 0x10B) { Note("[C0] not PE32 magic=0x%X", (unsigned)magic); return; }
    uint32_t expRva = rd32(base + opt + 96);
    uint32_t expSz  = rd32(base + opt + 100);
    if (!expRva) { Note("[C0] export yok"); return; }
    uint8_t* exp = base + expRva;
    uint32_t numFuncs = rd32(exp + 20);
    uint32_t numNames = rd32(exp + 24);
    uint32_t funcRva  = rd32(exp + 28);
    uint32_t nameRva  = rd32(exp + 32);
    uint32_t ordRva   = rd32(exp + 36);
    (void)expSz; (void)numFuncs;

    const char* want[] = { "ent_next", "vec_for_ent", "vec_to_screen", "vec_to_angle" };
    void* resolved[] = { (void*)g_ent_next, (void*)g_vec_for_ent, (void*)g_vec_to_screen, (void*)g_vec_to_angle };

    /* exports.txt */
    {
        std::ofstream ex("C:\\zula\\exports.txt", std::ios::out | std::ios::trunc);
        if (ex) {
            for (uint32_t i = 0; i < numNames; i++) {
                uint32_t nr = rd32(base + nameRva + i * 4);
                const char* nm = (const char*)(base + nr);
                uint16_t ord = 0; sread(base + ordRva + i * 2, &ord, 2);
                uint32_t fr = rd32(base + funcRva + (uint32_t)ord * 4);
                char line[256];
                _snprintf_s(line, _TRUNCATE, "%s ord=%u rva=0x%X\n", nm, (unsigned)ord, (unsigned)fr);
                ex << line;
            }
            ex.close();
        }
        Note("[C0] exports.txt yazildi names=%u", (unsigned)numNames);
    }

    for (int w = 0; w < 4; w++) {
        uint32_t foundRva = 0; int found = 0; uint16_t foundOrd = 0;
        for (uint32_t i = 0; i < numNames; i++) {
            uint32_t nr = rd32(base + nameRva + i * 4);
            const char* nm = (const char*)(base + nr);
            /* guvenli string compare */
            bool eq = true;
            const char* a = nm; const char* b = want[w];
            for (int k = 0; k < 64; k++) {
                char ca = a[k]; char cb = b[k];
                if (ca != cb) { eq = false; break; }
                if (ca == 0) break;
            }
            if (!eq) continue;
            uint16_t ord = 0; sread(base + ordRva + i * 2, &ord, 2);
            uint32_t fr = rd32(base + funcRva + (uint32_t)ord * 4);
            foundRva = fr; foundOrd = ord; found = 1; break;
        }
        uint8_t* addr = (uint8_t*)resolved[w];
        uint32_t rva = addr ? (uint32_t)(addr - base) : 0;
        /* 40 byte hex dump */
        unsigned char buf[40] = {0};
        if (addr) sread(addr, buf, sizeof(buf));
        char hx[128]; hex_dump(hx, sizeof(hx), buf, 40);
        const char* retKind = "?";
        /* basit ret analizi: C2 xx xx = ret imm16, C3 = ret */
        for (int i = 0; i < 36; i++) {
            if (buf[i] == 0xC3) { retKind = "ret(cdecl)"; break; }
            if (buf[i] == 0xC2 && i + 2 < 40) { retKind = "retN(stdcall)"; break; }
        }
        Note("[C0] name=%s found=%d ord=%u rva=0x%X resolved_rva=0x%X match=%d ret=%s",
             want[w], found, (unsigned)foundOrd, (unsigned)foundRva, (unsigned)rva,
             (found && foundRva == rva) ? 1 : 0, retKind);
        Note("[C0] hex %s: %s", want[w], hx);
    }
}

static struct FazcCand { void* ent; uint8_t cls; float tx,ty,tz; uint32_t d0; } g_cands[64];
static int g_candN = 0;
static bool g_c1done = false;
static bool g_c2done = false;
static bool g_c3done = false;

static void fazc_c1(void)
{
    if (g_c1done) return;
    g_c1done = true;
    g_candN = 0;

    uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
    if (!base) { Note("[C1] lib yok"); return; }
    uint32_t head = rd32(base + 0x273E80);
    void* first = (void*)(uintptr_t)head;
    void* it = first;
    void* headPtr = first;
    int mat_ok = 0;
    int aday = 0;
    char adayList[256] = {0};
    int adayCountListed = 0;

    for (int i = 0; i < 32 && it; i++) {
        uint8_t* p = (uint8_t*)it;
        uint32_t d0 = rd32(p);
        uint8_t cls = (uint8_t)((d0 >> 24) & 0xFF);
        unsigned char h0[16] = {0}; sread(p, h0, 16);
        unsigned char h3[80] = {0}; sread(p + 0x3B0, h3, 80);
        char h0s[64]; hex_dump(h0s, sizeof(h0s), h0, 16);
        char h3s0[96]; hex_dump(h3s0, sizeof(h3s0), h3, 32);
        char h3s1[96]; hex_dump(h3s1, sizeof(h3s1), h3 + 32, 32);
        char h3s2[64]; hex_dump(h3s2, sizeof(h3s2), h3 + 64, 16);

        /* +3DC = dunya konumu (3 float) - B logunda dogrulanan kaynak */
        float tx = rdflt(p + 0x3DC);
        float ty = rdflt(p + 0x3E0);
        float tz = rdflt(p + 0x3E4);
        bool tFinite = is_finite_f(tx) && is_finite_f(ty) && is_finite_f(tz);
        bool tNonZero = (tx != 0.f || ty != 0.f || tz != 0.f);
        bool tRange = tFinite && tNonZero && fabsf(tx) < 100000.f && fabsf(ty) < 100000.f && fabsf(tz) < 100000.f;

        /* eski matris denemesi (bilgi): +3B0 bazli 4x4 row-major kontrolu */
        float m[16]; for (int k = 0; k < 16; k++) m[k] = rdflt(p + 0x3B0 + k * 4);
        float l0 = sqrtf(m[0]*m[0]+m[1]*m[1]+m[2]*m[2]);
        float l1 = sqrtf(m[4]*m[4]+m[5]*m[5]+m[6]*m[6]);
        float l2 = sqrtf(m[8]*m[8]+m[9]*m[9]+m[10]*m[10]);
        bool finiteAll=true; for(int k=0;k<16;k++) if(!is_finite_f(m[k])) finiteAll=false;
        bool matOk = finiteAll && l0>0.95f&&l0<1.05f && l1>0.95f&&l1<1.05f && l2>0.95f&&l2<1.05f;
        if (matOk) mat_ok++;

        bool isAday = tRange; /* pos_src adayi: +3DC gecerli float */
        if (isAday) {
            if (g_candN < 64) { g_cands[g_candN].ent = it; g_cands[g_candN].cls = cls; g_cands[g_candN].tx=tx; g_cands[g_candN].ty=ty; g_cands[g_candN].tz=tz; g_cands[g_candN].d0=d0; g_candN++; }
            aday++;
            if (adayCountListed < 8) {
                char tmp[32];
                _snprintf_s(tmp, _TRUNCATE, "%s%p", (adayCountListed?",":""), it);
                strncat_s(adayList, tmp, _TRUNCATE);
                adayCountListed++;
            }
        }

        Note("[C1] n=%d adr=%p cls=%02X d0=%08X mat3B0=%d pos3DC=(%.2f,%.2f,%.2f) ok=%d",
             i, it, (unsigned)cls, (unsigned)d0, matOk?1:0, tx,ty,tz, isAday?1:0);
        Note("[C1] +00: %s", h0s);
        Note("[C1] +3B0: %s", h3s0);
        Note("[C1] +3D0: %s", h3s1);
        Note("[C1] +3F0: %s", h3s2);

        void* next = g_ent_next(it);
        if (!next || next == it || next == first || next == headPtr) break;
        it = next;
    }
    Note("[C1] dugum=32 mat3B0_ok=%d aday_pos3DC=%d ilk8=%s", mat_ok, aday, adayList);
}

static void fazc_c2(void)
{
    if (g_c2done) return;
    if (!g_c1done) return;
    g_c2done = true;
    int n = g_candN < 8 ? g_candN : 8;
    for (int i = 0; i < n; i++) {
        FazcCand& c = g_cands[i];
        /* a) sabit nokta /1024 adaylari (ham int32 okunup 1024'e bolunmus) - +68 ve +3DC int yorum */
        int32_t ax=0,ay=0,az=0; sread((uint8_t*)c.ent + 0x68, &ax,4); sread((uint8_t*)c.ent + 0x6C, &ay,4); sread((uint8_t*)c.ent + 0x70, &az,4);
        float afx = (float)ax / 1024.0f; float afy = (float)ay / 1024.0f; float afz = (float)az / 1024.0f;
        /* b) vec_for_ent */
        Vec3 bpos{0,0,0}; Vec3* bret = nullptr;
        __try { bret = g_vec_for_ent(&bpos, c.ent); } __except(EXCEPTION_EXECUTE_HANDLER) { bret = (Vec3*)-1; }
        /* c) +3DC float (C1 kaynagi) */
        float cx=c.tx, cy=c.ty, cz=c.tz;
        int bBad = (bret == (Vec3*)-1) || (((int)bpos.x) == (int)0x80000000) || (((int)bpos.y) == (int)0x80000000) || (!is_finite_f(bpos.x)) || (bpos.x==0.f&&bpos.y==0.f&&bpos.z==0.f);
        Note("[C2] i=%d ent=%p cls=%02X a68=(%.1f,%.1f,%.1f) b=(%.1f,%.1f,%.1f)%s c3DC=(%.2f,%.2f,%.2f)",
             i, c.ent, (unsigned)c.cls, afx,afy,afz, bpos.x,bpos.y,bpos.z, bBad?" BAD":"", cx,cy,cz);
    }
    if (g_candN == 0) Note("[C2] aday yok");
    Note("[C2] secim=+3DC_float (vec_for_ent bu dugum turunde INT_MIN/uyusmaz -> elendi)");
}


struct Mat4 { float m[16]; };

static bool mat4_read(uint32_t addr, Mat4& o)
{
    if (!addr) return false;
    return sread((const void*)(uintptr_t)addr, o.m, sizeof(o.m)) != 0;
}

static float v3len(float x,float y,float z){ return sqrtf(x*x+y*y+z*z); }
static float v3dot(float ax,float ay,float az,float bx,float by,float bz){ return ax*bx+ay*by+az*bz; }

static void mul_row(const Mat4& M, float x,float y,float z,float w, float out[4])
{
    /* row-vector * matrix (D3D row-major style): out[j] = sum_i v[i]*M[i][j] */
    out[0] = x*M.m[0]  + y*M.m[4]  + z*M.m[8]  + w*M.m[12];
    out[1] = x*M.m[1]  + y*M.m[5]  + z*M.m[9]  + w*M.m[13];
    out[2] = x*M.m[2]  + y*M.m[6]  + z*M.m[10] + w*M.m[14];
    out[3] = x*M.m[3]  + y*M.m[7]  + z*M.m[11] + w*M.m[15];
}
static void mul_col(const Mat4& M, float x,float y,float z,float w, float out[4])
{
    /* column-vector: out = M * v */
    out[0] = M.m[0]*x  + M.m[1]*y  + M.m[2]*z  + M.m[3]*w;
    out[1] = M.m[4]*x  + M.m[5]*y  + M.m[6]*z  + M.m[7]*w;
    out[2] = M.m[8]*x  + M.m[9]*y  + M.m[10]*z + M.m[11]*w;
    out[3] = M.m[12]*x + M.m[13]*y + M.m[14]*z + M.m[15]*w;
}

static bool layout_row_ok(const Mat4& V)
{
    float l0=v3len(V.m[0],V.m[1],V.m[2]);
    float l1=v3len(V.m[4],V.m[5],V.m[6]);
    float l2=v3len(V.m[8],V.m[9],V.m[10]);
    float d01=fabsf(v3dot(V.m[0],V.m[1],V.m[2], V.m[4],V.m[5],V.m[6]));
    float d02=fabsf(v3dot(V.m[0],V.m[1],V.m[2], V.m[8],V.m[9],V.m[10]));
    float d12=fabsf(v3dot(V.m[4],V.m[5],V.m[6], V.m[8],V.m[9],V.m[10]));
    return l0>0.95f&&l0<1.05f&&l1>0.95f&&l1<1.05f&&l2>0.95f&&l2<1.05f&&d01<0.05f&&d02<0.05f&&d12<0.05f;
}
static bool layout_col_ok(const Mat4& V)
{
    float l0=v3len(V.m[0],V.m[4],V.m[8]);
    float l1=v3len(V.m[1],V.m[5],V.m[9]);
    float l2=v3len(V.m[2],V.m[6],V.m[10]);
    float d01=fabsf(v3dot(V.m[0],V.m[4],V.m[8], V.m[1],V.m[5],V.m[9]));
    float d02=fabsf(v3dot(V.m[0],V.m[4],V.m[8], V.m[2],V.m[6],V.m[10]));
    float d12=fabsf(v3dot(V.m[1],V.m[5],V.m[9], V.m[2],V.m[6],V.m[10]));
    return l0>0.95f&&l0<1.05f&&l1>0.95f&&l1<1.05f&&l2>0.95f&&l2<1.05f&&d01<0.05f&&d02<0.05f&&d12<0.05f;
}

static bool proj_pattern_ok(const Mat4& P)
{
    bool a = (fabsf(P.m[11]) > 0.5f && fabsf(P.m[15]) < 0.1f);
    bool b = (fabsf(P.m[14]) > 0.5f && fabsf(P.m[15]) < 0.1f);
    return a || b;
}

static void cam_from_view_row(const Mat4& V, float out[3])
{
    float tx=V.m[12], ty=V.m[13], tz=V.m[14];
    out[0] = -(tx*V.m[0] + ty*V.m[1] + tz*V.m[2]);
    out[1] = -(tx*V.m[4] + ty*V.m[5] + tz*V.m[6]);
    out[2] = -(tx*V.m[8] + ty*V.m[9] + tz*V.m[10]);
}
static void cam_from_view_col(const Mat4& V, float out[3])
{
    float tx=V.m[3], ty=V.m[7], tz=V.m[11];
    out[0] = -(V.m[0]*tx + V.m[4]*ty + V.m[8]*tz);
    out[1] = -(V.m[1]*tx + V.m[5]*ty + V.m[9]*tz);
    out[2] = -(V.m[2]*tx + V.m[6]*ty + V.m[10]*tz);
}

static bool g_c3bdone = false;

static void fazc_c3b(void)
{
    if (g_c3bdone) return;
    if (!g_c2done) return;

    uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
    if (!base) { Note("[C3b] lib yok"); g_c3bdone=true; return; }

    uint32_t matVptr = rd32(base + 0x252174); /* matView ptr */
    uint32_t matPptr = rd32(base + 0x25217C); /* matProj ptr */
    Mat4 V={}, P={};
    bool vOk = mat4_read(matVptr, V);
    bool pOk = mat4_read(matPptr, P);
    if (!vOk || !pOk) {
        static ULONGLONG s_last=0; ULONGLONG now=GetTickCount64();
        if(!s_last||(now-s_last)>2000){ s_last=now; Note("[C3b0] matris yok Vptr=%08X Pptr=%08X vOk=%d pOk=%d", (unsigned)matVptr,(unsigned)matPptr,(int)vOk,(int)pOk); }
        return;
    }

    bool rowOk = layout_row_ok(V);
    bool colOk = layout_col_ok(V);
    bool pRow = proj_pattern_ok(P);
    const char* layoutV = rowOk ? "row" : (colOk ? "col" : "none");
    const char* layoutP = (fabsf(P.m[11])>0.5f && fabsf(P.m[15])<0.1f) ? "row(m11)" : ((fabsf(P.m[14])>0.5f && fabsf(P.m[15])<0.1f) ? "col(m14)" : "unknown");

    float camW[3] = {0,0,0};
    bool selfOk = false;
    const char* useLayout = "none";
    float selfDx=9, selfDy=9, selfW=0;

    D3DVIEWPORT9 vp = {}; bool vpOk = false;
    if (g_dev9) { __try { vpOk = SUCCEEDED(g_dev9->GetViewport(&vp)); } __except(EXCEPTION_EXECUTE_HANDLER) { vpOk=false; } }
    if (!vpOk || vp.Width==0 || vp.Height==0) {
        static ULONGLONG s_last=0; ULONGLONG now=GetTickCount64();
        if(!s_last||(now-s_last)>2000){ s_last=now; Note("[C3b0] viewport yok vpOk=%d w=%u h=%u", (int)vpOk,(unsigned)vp.Width,(unsigned)vp.Height); }
        return;
    }

    auto tryLayout = [&](bool rowLayout)->bool{
        float c[3]; if(rowLayout) cam_from_view_row(V,c); else cam_from_view_col(V,c);
        /* kameranin kendisi w=0 verir; forward'a 200 birim ilerlet */
        float fwd[3];
        if(rowLayout) { fwd[0]=V.m[2]; fwd[1]=V.m[6]; fwd[2]=V.m[10]; } /* 3. kolon = world forward */
        else          { fwd[0]=V.m[8]; fwd[1]=V.m[9]; fwd[2]=V.m[10]; } /* 3. satir */
        auto testPt = [&](float sign)->bool{
            float px=c[0]+fwd[0]*200.f*sign, py=c[1]+fwd[1]*200.f*sign, pz=c[2]+fwd[2]*200.f*sign;
            float vv[4]; if(rowLayout) mul_row(V,px,py,pz,1.f,vv); else mul_col(V,px,py,pz,1.f,vv);
            float vc[4]; if(rowLayout) mul_row(P,vv[0],vv[1],vv[2],vv[3],vc); else mul_col(P,vv[0],vv[1],vv[2],vv[3],vc);
            float w = vc[3];
            if (!(w > 0.0001f) || !is_finite_f(w)) return false;
            float ndcx = vc[0]/w, ndcy = vc[1]/w;
            float sx = (ndcx*0.5f+0.5f) * (float)vp.Width + (float)vp.X;
            float sy = (-ndcy*0.5f+0.5f) * (float)vp.Height + (float)vp.Y;
            float cxp = (float)vp.X + (float)vp.Width*0.5f;
            float cyp = (float)vp.Y + (float)vp.Height*0.5f;
            selfDx = fabsf(sx-cxp)/(float)vp.Width;
            selfDy = fabsf(sy-cyp)/(float)vp.Height;
            selfW = w;
            camW[0]=c[0]; camW[1]=c[1]; camW[2]=c[2];
            return (selfDx < 0.05f && selfDy < 0.05f);
        };
        if (testPt(1.f)) return true;
        if (testPt(-1.f)) return true;
        return false;
    };

    if (rowOk && tryLayout(true)) { selfOk=true; useLayout="row"; }
    else if (colOk && tryLayout(false)) { selfOk=true; useLayout="col"; }
    else {
        if (!selfOk && tryLayout(true)) { selfOk=true; useLayout="row(force)"; }
        if (!selfOk && tryLayout(false)) { selfOk=true; useLayout="col(force)"; }
    }

    Note("[C3b0] Vptr=%08X Pptr=%08X view_ok=%d proj_pat=%d layout_view=%s layout_proj=%s selftest=%s dx=%.4f dy=%.4f w=%.3f cam=(%.1f,%.1f,%.1f)",
         (unsigned)matVptr,(unsigned)matPptr, (rowOk||colOk)?1:0, (int)pRow, layoutV, layoutP, selfOk?"GECTI":"GECMEDI", selfDx,selfDy,selfW, camW[0],camW[1],camW[2]);
    Note("[C3b1] vp=%d,%d,%u,%u", (int)vp.X,(int)vp.Y,(unsigned)vp.Width,(unsigned)vp.Height);
    Note("[C3b0] V row0=(%.4f,%.4f,%.4f,%.4f) row3=(%.4f,%.4f,%.4f,%.4f)", V.m[0],V.m[1],V.m[2],V.m[3], V.m[12],V.m[13],V.m[14],V.m[15]);
    Note("[C3b0] P row0=(%.4f,%.4f,%.4f,%.4f) row3=(%.4f,%.4f,%.4f,%.4f)", P.m[0],P.m[1],P.m[2],P.m[3], P.m[12],P.m[13],P.m[14],P.m[15]);

    if (!selfOk) {
        static ULONGLONG s_last=0; ULONGLONG now=GetTickCount64();
        if(!s_last||(now-s_last)>3000){ s_last=now; Note("[C3b0] selftest GECMEDI - retry (matrisler degisiyor olabilir)"); }
        return;
    }
    g_c3bdone = true;

    int gecen = 0; int mesafeDisi = 0;
    int n = g_candN;
    for (int i = 0; i < n; i++) {
        FazcCand& c = g_cands[i];
        float vv[4], vc[4];
        bool row = (useLayout[0]=='r');
        if (row) { mul_row(V,c.tx,c.ty,c.tz,1.f,vv); mul_row(P,vv[0],vv[1],vv[2],vv[3],vc); }
        else     { mul_col(V,c.tx,c.ty,c.tz,1.f,vv); mul_col(P,vv[0],vv[1],vv[2],vv[3],vc); }
        float w = vc[3];
        if (!(w > 0.0001f) || !is_finite_f(w)) { if(i<16) Note("[C3b2] i=%d w=%.4f ARKA/INVALID", i, w); continue; }
        float ndcx = vc[0]/w, ndcy=vc[1]/w, ndcz=vc[2]/w;
        float sx = (ndcx*0.5f+0.5f) * (float)vp.Width + (float)vp.X;
        float sy = (-ndcy*0.5f+0.5f) * (float)vp.Height + (float)vp.Y;
        float dx = c.tx - camW[0], dy = c.ty - camW[1], dz = c.tz - camW[2];
        float dist = sqrtf(dx*dx+dy*dy+dz*dz);
        bool distOk = (dist >= 0.5f && dist <= 20000.f);
        bool onScr = (sx >= (float)vp.X && sx < (float)vp.X + (float)vp.Width && sy >= (float)vp.Y && sy < (float)vp.Y + (float)vp.Height && ndcz >= 0.f && ndcz <= 1.f);
        if (!distOk) mesafeDisi++;
        if (onScr && distOk) gecen++;
        if (i < 16) Note("[C3b2] i=%d pos=(%.1f,%.1f,%.1f) w=%.3f ndc=(%.3f,%.3f,%.3f) sx=%.1f sy=%.1f dist=%.1f %s",
                         i,c.tx,c.ty,c.tz,w,ndcx,ndcy,ndcz,sx,sy,dist, (onScr&&distOk)?"GECTI":"DIS");
    }
    Note("[C3b3] aday=%d gecen=%d mesafe_disi=%d selftest=GECTI layout=%s", n, gecen, mesafeDisi, useLayout);
}



static bool g_d0done = false;
static bool g_d0pass = false;
static int  g_d0layout = 0; /* 0=row 1=col */
static float g_d0cam[3] = {0,0,0};
static Mat4  g_d0V={}, g_d0P={};
static D3DVIEWPORT9 g_d0vp={};

static void fazd05_tick()
{
    const char* B = g_d05Build[0] ? g_d05Build : "?";
    uintptr_t selfBase = 0;
    __try {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery((void*)&fazd05_tick, &mbi, sizeof(mbi))) selfBase = (uintptr_t)mbi.AllocationBase;
    } __except(EXCEPTION_EXECUTE_HANDLER) { selfBase = 0; }

    /* -------- D0.5a -------- */
    if (!g_d05aLogged) {
        if (g_d05BaseShared < 0 && g_d05Shared) { g_d05BaseShared = (LONG)InterlockedCompareExchange((volatile LONG*)g_d05Shared, 0, 0); g_d05StartMs = GetTickCount64(); g_d05LocalFrames = 0; }
        if (g_d05BaseShared < 0) { g_d05StartMs = GetTickCount64(); g_d05LocalFrames = 0; g_d05BaseShared = 0; }
        LONG localNow = g_d05LocalFrames;
        if (localNow >= 120) {
            LONG sharedNow = g_d05Shared ? (LONG)InterlockedCompareExchange((volatile LONG*)g_d05Shared, 0, 0) : localNow;
            LONG delta = sharedNow - g_d05BaseShared;
            double artis = (localNow > 0) ? ((double)delta / (double)localNow) : 0.0;

            /* modul listesi */
            char modBuf[512]; modBuf[0]=0; int modCount=0;
            __try {
                HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
                if (snap != INVALID_HANDLE_VALUE) {
                    MODULEENTRY32 me32{}; me32.dwSize = sizeof(me32);
                    if (Module32First(snap, &me32)) {
                        do {
                            if (modCount < 6) {
                                char one[96];
                                _snprintf_s(one,sizeof(one),_TRUNCATE,"%s%s@%p+0x%X", (modCount?",":""), me32.szModule, (void*)me32.modBaseAddr, (unsigned)me32.modBaseSize);
                                strncat_s(modBuf,sizeof(modBuf),one,_TRUNCATE);
                            }
                            modCount++;
                        } while (Module32Next(snap, &me32));
                    }
                    CloseHandle(snap);
                }
            } __except(EXCEPTION_EXECUTE_HANDLER) { _snprintf_s(modBuf,sizeof(modBuf),_TRUNCATE,"NOREAD"); }

            /* map tabanlarini tara: MEM_PRIVATE/MEM_MAPPED executable + MZ */
            char mapBuf[256]; mapBuf[0]=0; int mapCount=0;
            __try {
                uintptr_t addr = 0;
                while (addr < 0x7FFF0000) {
                    MEMORY_BASIC_INFORMATION mbi{};
                    SIZE_T q = VirtualQuery((void*)addr, &mbi, sizeof(mbi));
                    if (q == 0) break;
                    if (mbi.State == MEM_COMMIT && (mbi.Type == MEM_PRIVATE || mbi.Type == MEM_MAPPED) &&
                        (mbi.Protect == PAGE_EXECUTE_READ || mbi.Protect == PAGE_EXECUTE_READWRITE || mbi.Protect == PAGE_EXECUTE_WRITECOPY || mbi.Protect == PAGE_READWRITE || mbi.Protect == PAGE_READONLY)) {
                        bool hasMz = false;
                        __try { unsigned char* p=(unsigned char*)mbi.BaseAddress; hasMz = (p[0]=='M' && p[1]=='Z'); } __except(EXCEPTION_EXECUTE_HANDLER) { hasMz=false; }
                        if (hasMz) {
                            char one[64];
                            _snprintf_s(one,sizeof(one),_TRUNCATE,"%s%p(sz=0x%X,t=%s)", (mapCount?",":""), mbi.BaseAddress, (unsigned)mbi.RegionSize, (mbi.Type==MEM_PRIVATE?"PRV":"MAP"));
                            if (strlen(mapBuf) + strlen(one) + 2 < sizeof(mapBuf)) strncat_s(mapBuf,sizeof(mapBuf),one,_TRUNCATE);
                            mapCount++;
                        }
                    }
                    uintptr_t next = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
                    if (next <= addr) break;
                    addr = next;
                }
            } __except(EXCEPTION_EXECUTE_HANDLER) { _snprintf_s(mapBuf,sizeof(mapBuf),_TRUNCATE,"NOREAD"); }

            /* aktif hook trampoline (Present) */
            void* tramp = (void*)g_origPresent9;
            int artisInt = (int)(artis + 0.5);
            if (artisInt < 1) artisInt = 1;
            const char* islem = (artis > 1.50) ? "restart-gerekli" : "tamam";
            /* KANIT satiri (D0.5a) */
            Note("[D05a] map_sayisi=%d sayac_artis=%d aktif_taban=%p islem=%s",
                 mapCount, artisInt, (void*)selfBase, islem);
            /* tanisal detay */
            g_d05ArtisRaw = (float)artis;
            g_d05ArtisOk = (artis > 0.50 && artis < 1.50);
            Note("[D05a][build %s] artis_raw=%.2f shared_raw=%ld delta=%ld local=%ld tabanlar=%s trampoline=%p",
                 B, artis, sharedNow, delta, localNow, mapBuf[0]?mapBuf:"NOREAD", tramp);
            Note("[D05a][build %s] mod_count=%d mods=%s", B, modCount, modBuf[0]?modBuf:"NOREAD");
            g_d05aLogged = true;
        }
    }

    /* -------- D0.5b -------- */
    static int  d5b_frame = 0;
    static uint32_t d5b_mePtr[5] = {};
    static uint32_t d5b_camPtr[5] = {};
    static bool d5b_ready = false;
    if (!g_d05bLogged) {
        uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
        if (base) {
            uint32_t mePtr  = rd32(base + 0x251770 + 0x928);
            uint32_t camPtr = rd32(base + 0x251770 + 0x918);
            if (d5b_frame < 5) { d5b_mePtr[d5b_frame]=mePtr; d5b_camPtr[d5b_frame]=camPtr; d5b_frame++; }
            if (d5b_frame >= 5 && !d5b_ready) d5b_ready = true;

            if (d5b_ready) {
                /* ENGINE_VARS+0x910..0x930 (32B = 8 DWORD) hexdump */
                char engv[256]; engv[0]=0;
                __try {
                    uint32_t dv[8]={};
                    for(int i=0;i<8;i++) dv[i]=rd32(base + 0x251770 + 0x910 + i*4);
                    _snprintf_s(engv,sizeof(engv),_TRUNCATE,
                        "910=%08X 914=%08X 918=%08X 91C=%08X 920=%08X 924=%08X 928=%08X 92C=%08X",
                        dv[0],dv[1],dv[2],dv[3],dv[4],dv[5],dv[6],dv[7]);
                } __except(EXCEPTION_EXECUTE_HANDLER) { _snprintf_s(engv,sizeof(engv),_TRUNCATE,"NOREAD"); }
                Note("[D05b][build %s] engv+910..930: %s", B, engv);

                auto ptrInfo = [&](uint32_t ptr, char* out, size_t outsz, const char* tag) {
                    out[0]=0;
                    if (!ptr) { _snprintf_s(out,outsz,_TRUNCATE,"%s=0x0 bolge=NULL degisim=N/A adaylar=NOREAD", tag); return; }
                    MEMORY_BASIC_INFORMATION mbi{}; SIZE_T q=0;
                    __try { q = VirtualQuery((void*)(uintptr_t)ptr, &mbi, sizeof(mbi)); } __except(EXCEPTION_EXECUTE_HANDLER) { q=0; }
                    const char* btype = "NOREAD";
                    const char* bstate = "NOREAD";
                    if (q) {
                        btype = (mbi.Type==MEM_IMAGE)?"MEM_IMAGE":(mbi.Type==MEM_PRIVATE)?"MEM_PRIVATE":(mbi.Type==MEM_MAPPED)?"MEM_MAPPED":"MEM_OTHER";
                        bstate = (mbi.State==MEM_COMMIT)?"COMMIT":(mbi.State==MEM_FREE)?"FREE":(mbi.State==MEM_RESERVE)?"RESERVE":"OTHER";
                    }
                    _snprintf_s(out,outsz,_TRUNCATE,"%s=0x%08X bolge=%s/%s", tag, (unsigned)ptr, btype, bstate);
                };

                char meInfo[128], camInfo[128];
                ptrInfo(d5b_mePtr[4], meInfo, sizeof(meInfo), "me");
                ptrInfo(d5b_camPtr[4], camInfo, sizeof(camInfo), "cam");
                bool meChg=false, camChg=false;
                for(int i=1;i<5;i++){ if(d5b_mePtr[i]!=d5b_mePtr[0]) meChg=true; if(d5b_camPtr[i]!=d5b_camPtr[0]) camChg=true; }
                Note("[D05b][build %s] %s degisim=%s %s degisim=%s", B, meInfo, meChg?"var":"yok", camInfo, camChg?"var":"yok");

                auto dump64 = [&](const char* tag, uint32_t ptr) {
                    if (!ptr) { Note("[D05b][build %s] %s hex=NOREAD(NULL)", B, tag); return; }
                    /* hexdump 64B (4x16) */
                    unsigned char buf[64]; memset(buf,0,sizeof(buf));
                    bool ok=true;
                    __try { memcpy(buf,(void*)(uintptr_t)ptr,64); } __except(EXCEPTION_EXECUTE_HANDLER) { ok=false; }
                    if (!ok) { Note("[D05b][build %s] %s hex=NOREAD(UNMAPPED)", B, tag); return; }
                    for(int row=0; row<4; row++){
                        char hx[160]; hx[0]=0;
                        char* w=hx; size_t rem=sizeof(hx);
                        for(int col=0; col<16; col++){
                            int n=_snprintf_s(w,rem,_TRUNCATE,"%s%02X",(col?" ":""), buf[row*16+col]);
                            if(n>0){ w+=n; rem-= (size_t)n; }
                        }
                        Note("[D05b][build %s] %s +%02X: %s", B, tag, row*16, hx);
                    }
                    /* tum float ucluleri (4 hizali), sonlu ve |v|<100000; +0x28/+0x3DC isaretle */
                    char cand[512]; cand[0]=0; int ccount=0;
                    int pickOfs = -1; float pickV[3] = {0,0,0}; bool pickOk = false;
                    bool has28=false, has3DC=false; float v28[3]={0,0,0}; float v3DC[3]={0,0,0};
                    for(int off=0; off+12 <= 64; off+=4){
                        float fv[3]; memcpy(&fv[0], buf+off, 12);
                        bool fin = is_finite_f(fv[0]) && is_finite_f(fv[1]) && is_finite_f(fv[2]);
                        if(!fin) continue;
                        if(fabsf(fv[0])>=100000.f || fabsf(fv[1])>=100000.f || fabsf(fv[2])>=100000.f) continue;
                        bool nonZero = (fabsf(fv[0])+fabsf(fv[1])+fabsf(fv[2]) >= 0.001f);
                        const char* mark = "";
                        if (off==0x28) { mark = " [+0x28]"; if(nonZero){ has28=true; v28[0]=fv[0]; v28[1]=fv[1]; v28[2]=fv[2]; } }
                        else if (off==0x3C) { mark = " [+0x3DC-ish40]"; }
                        /* +0x3DC goreli isaret: dump 64B icinde 0x3C yok, ama +0x28 dahil */
                        if (!nonZero) continue;
                        char one[112];
                        _snprintf_s(one,sizeof(one),_TRUNCATE,"%s+0x%02X(%.2f,%.2f,%.2f)%s", (ccount?",":""), off, fv[0],fv[1],fv[2], mark);
                        if (strlen(cand)+strlen(one)+2 < sizeof(cand)) strncat_s(cand,sizeof(cand),one,_TRUNCATE);
                        else { Note("[D05b][build %s] %s adaylar(%d..): %s", B, tag, ccount, cand); cand[0]=0; strncat_s(cand,sizeof(cand),one,_TRUNCATE); }
                        ccount++;
                    }
                    /* +0x3DC ayri oku (64B dump disinda olabilir) */
                    if (ptr) {
                        float fv3[3] = { rdflt((uint8_t*)(uintptr_t)ptr + 0x3DC), rdflt((uint8_t*)(uintptr_t)ptr + 0x3E0), rdflt((uint8_t*)(uintptr_t)ptr + 0x3E4) };
                        bool fin3 = is_finite_f(fv3[0])&&is_finite_f(fv3[1])&&is_finite_f(fv3[2]);
                        bool nz3 = fin3 && (fabsf(fv3[0])+fabsf(fv3[1])+fabsf(fv3[2]) >= 0.001f) && fabsf(fv3[0])<100000.f && fabsf(fv3[1])<100000.f && fabsf(fv3[2])<100000.f;
                        Note("[D05b][build %s] %s +0x3DC=(%.2f,%.2f,%.2f) gecerli=%d", B, tag, fv3[0],fv3[1],fv3[2], nz3?1:0);
                        if (nz3) { has3DC=true; v3DC[0]=fv3[0]; v3DC[1]=fv3[1]; v3DC[2]=fv3[2]; }
                    }
                    /* secim: +0x3DC oncelik, yoksa +0x28 */
                    if (has3DC) { pickOfs = 0x3DC; pickV[0]=v3DC[0]; pickV[1]=v3DC[1]; pickV[2]=v3DC[2]; pickOk=true; }
                    else if (has28) { pickOfs = 0x28; pickV[0]=v28[0]; pickV[1]=v28[1]; pickV[2]=v28[2]; pickOk=true; }
                    if (ccount==0) _snprintf_s(cand,sizeof(cand),_TRUNCATE,"NOREAD/NONFINITE");
                    Note("[D05b][build %s] %s adaylar(n=%d): %s", B, tag, ccount, cand[0]?cand:"NOREAD");
                    /* sonucu kaydet */
                    if (!strcmp(tag,"me")) { g_d05_mePtr = ptr; g_d05_meOfs = pickOfs; g_d05_meRefOk = pickOk; if(pickOk){ g_d05_meRef[0]=pickV[0]; g_d05_meRef[1]=pickV[1]; g_d05_meRef[2]=pickV[2]; } }
                    if (!strcmp(tag,"cam")) { g_d05_camPtr = ptr; g_d05_camOfs = pickOfs; g_d05_camRefOk = pickOk; if(pickOk){ g_d05_camRef[0]=pickV[0]; g_d05_camRef[1]=pickV[1]; g_d05_camRef[2]=pickV[2]; } }
                };

                dump64("me", d5b_mePtr[4]);
                dump64("cam", d5b_camPtr[4]);
                /* KANIT satiri (D0.5b) */
                Note("[D05b] me=0x%X aday_ofs=0x%X cam=0x%X aday_ofs=0x%X",
                     (unsigned)g_d05_mePtr, (g_d05_meOfs>=0?(unsigned)g_d05_meOfs:0u),
                     (unsigned)g_d05_camPtr, (g_d05_camOfs>=0?(unsigned)g_d05_camOfs:0u));
                Note("[D05b][build %s] meRef=%s(%.2f,%.2f,%.2f) camRef=%s(%.2f,%.2f,%.2f)", B,
                     g_d05_meRefOk?"":"YOK", g_d05_meRef[0],g_d05_meRef[1],g_d05_meRef[2],
                     g_d05_camRefOk?"":"YOK", g_d05_camRef[0],g_d05_camRef[1],g_d05_camRef[2]);
                g_d05bLogged = true;
            }
        }
    }
}

static float d05_deg(float rad){ return rad * 57.2957795f; }
static float d05_ang(float ax,float ay,float az, float bx,float by,float bz){
    float la=sqrtf(ax*ax+ay*ay+az*az); float lb=sqrtf(bx*bx+by*by+bz*bz);
    if(la<0.0001f||lb<0.0001f) return 9999.f;
    float d=(ax*bx+ay*by+az*bz)/(la*lb); if(d>1.f) d=1.f; if(d<-1.f) d=-1.f;
    return d05_deg(acosf(d));
}

static void fazd05c(void)
{
    if (g_d0c5done || g_d05cLogged) return;
    /* artis_raw 1.00 dogrulanmadan olcme baslama */
    if (!g_d05aLogged || !g_d05ArtisOk) return;
    if (!g_c2done) return; /* adaylar hazir olmadan olcme yapma */
    const char* B = g_d05Build[0] ? g_d05Build : "?";
    uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
    if (!base) {
        Note("[D05c][build %s] gate=GECMEDI reason=acknex_base_NOREAD", B);
        g_d0c5done = true; g_d05cLogged = true; return;
    }

    /* --- ayni karede tum okumalar --- */
    uint32_t matVptr = rd32(base + 0x252174);
    uint32_t matPptr = rd32(base + 0x25217C);
    Mat4 V={}, P={};
    bool vOk = mat4_read(matVptr, V);
    bool pOk = mat4_read(matPptr, P);
    D3DVIEWPORT9 vp={}; bool vpOk=false;
    if (g_dev9) { __try { vpOk = SUCCEEDED(g_dev9->GetViewport(&vp)); } __except(EXCEPTION_EXECUTE_HANDLER) { vpOk=false; } }

    /* raw M/P 16 float log helper (failure path) */
    auto logRawMP = [&]() {
        if (!vOk) { Note("[D05c][build %s] M16=NOREAD(UNMAPPED) ptr=%08X", B, (unsigned)matVptr); }
        else {
            char b1[256], b2[256], b3[256], b4[256];
            _snprintf_s(b1,sizeof(b1),_TRUNCATE,"%.4f,%.4f,%.4f,%.4f", V.m[0],V.m[1],V.m[2],V.m[3]);
            _snprintf_s(b2,sizeof(b2),_TRUNCATE,"%.4f,%.4f,%.4f,%.4f", V.m[4],V.m[5],V.m[6],V.m[7]);
            _snprintf_s(b3,sizeof(b3),_TRUNCATE,"%.4f,%.4f,%.4f,%.4f", V.m[8],V.m[9],V.m[10],V.m[11]);
            _snprintf_s(b4,sizeof(b4),_TRUNCATE,"%.4f,%.4f,%.4f,%.4f", V.m[12],V.m[13],V.m[14],V.m[15]);
            Note("[D05c][build %s] M16 row0=[%s] row1=[%s] row2=[%s] row3=[%s]", B, b1,b2,b3,b4);
        }
        if (!pOk) { Note("[D05c][build %s] P16=NOREAD(UNMAPPED) ptr=%08X", B, (unsigned)matPptr); }
        else {
            char b1[256], b2[256], b3[256], b4[256];
            _snprintf_s(b1,sizeof(b1),_TRUNCATE,"%.4f,%.4f,%.4f,%.4f", P.m[0],P.m[1],P.m[2],P.m[3]);
            _snprintf_s(b2,sizeof(b2),_TRUNCATE,"%.4f,%.4f,%.4f,%.4f", P.m[4],P.m[5],P.m[6],P.m[7]);
            _snprintf_s(b3,sizeof(b3),_TRUNCATE,"%.4f,%.4f,%.4f,%.4f", P.m[8],P.m[9],P.m[10],P.m[11]);
            _snprintf_s(b4,sizeof(b4),_TRUNCATE,"%.4f,%.4f,%.4f,%.4f", P.m[12],P.m[13],P.m[14],P.m[15]);
            Note("[D05c][build %s] P16 row0=[%s] row1=[%s] row2=[%s] row3=[%s]", B, b1,b2,b3,b4);
        }
    };

    if (!vOk || !pOk) {
        logRawMP();
        Note("[D05c][build %s] A_wtv=NOREAD B_wtv=NOREAD C_wtv=NOREAD A_ctw=NOREAD B_ctw=NOREAD C_ctw=NOREAD sec_mod=yok secilen_konum=NOREAD merkez_dx=NOREAD dy=NOREAD gate=GECMEDI", B);
        g_d0c5done = true; g_d05cLogged = true; return;
    }

    /* kamera adaylari */
    float camA[3]; cam_from_view_row(V, camA); /* -(t.r0,t.r1,t.r2) */
    float camT[3] = { V.m[12], V.m[13], V.m[14] }; /* t (row3 / translation) */
    float r0[3] = { V.m[0], V.m[1], V.m[2] };
    float r1[3] = { V.m[4], V.m[5], V.m[6] };
    float r2[3] = { V.m[8], V.m[9], V.m[10] };
    float c0[3] = { V.m[0], V.m[4], V.m[8] };
    float c1[3] = { V.m[1], V.m[5], V.m[9] };
    float c2[3] = { V.m[2], V.m[6], V.m[10] };

    /* pan/tilt: viewAnchor +0x34/+0x38, 1024'e bol => radyan */
    uint32_t viewAnchor = view_anchor(base);
    float pan=0.f, tilt=0.f; bool panOk=false;
    if (viewAnchor) {
        int32_t panI=0, tiltI=0;
        __try { sread((uint8_t*)(uintptr_t)viewAnchor+0x34,&panI,4); sread((uint8_t*)(uintptr_t)viewAnchor+0x38,&tiltI,4); panOk=true; } __except(EXCEPTION_EXECUTE_HANDLER){ panOk=false; }
        pan = (float)panI / 1024.f; tilt = (float)tiltI / 1024.f;
    }
    const float D2R = 0.0174532925f;
    float pr = pan*D2R, tr = tilt*D2R;
    float cp=cosf(pr), sp=sinf(pr), ct=cosf(tr), st=sinf(tr);

    /* 4 ileri vektor varyanti: yatay ±cos, z ±sin(tilt) */
    float fwdV[4][3] = {
        { sp*ct,  cp*ct,  st },
        { sp*ct,  cp*ct, -st },
        { sp*(-ct), cp*(-ct), st },
        { sp*(-ct), cp*(-ct), -st }
    };

    auto dot3 = [&](float ax,float ay,float az, float bx,float by,float bz)->float{ return ax*bx+ay*by+az*bz; };
    auto len3 = [&](float ax,float ay,float az)->float{ return sqrtf(ax*ax+ay*ay+az*az); };
    auto angDeg = [&](float ax,float ay,float az, float bx,float by,float bz)->float{
        float la=len3(ax,ay,az), lb=len3(bx,by,bz);
        if(!(la>0.0001f) || !(lb>0.0001f)) return 9999.f;
        float d=dot3(ax,ay,az,bx,by,bz)/(la*lb); if(d>1.f)d=1.f; if(d<-1.f)d=-1.f; return acosf(d)*57.2957795f;
    };

    struct ModeRes { float avgRatio; float minRatio; float maxRatio; float dev; float minDist; int n; bool passA; bool passC; float minAng; bool passB; const char* name; float cam[3]; float fwd[3]; };
    auto evalMode = [&](const char* name, float camx,float camy,float camz, bool useRowDots, float fwdx,float fwdy,float fwdz)->ModeRes{
        ModeRes r{}; r.name=name; r.cam[0]=camx; r.cam[1]=camy; r.cam[2]=camz; r.fwd[0]=fwdx; r.fwd[1]=fwdy; r.fwd[2]=fwdz;
        r.minDist=999999.f; r.minRatio=999999.f; r.maxRatio=-999999.f; r.minAng=9999.f;
        float sum=0,sum2=0; int n=0;
        for(int i=0;i<g_candN && i<64;i++){
            FazcCand& cnd = g_cands[i];
            float dx=cnd.tx-camx, dy=cnd.ty-camy, dz=cnd.tz-camz;
            float dist = sqrtf(dx*dx+dy*dy+dz*dz);
            if(!(dist>0.01f) || !is_finite_f(dist)) continue;
            if(dist < r.minDist) r.minDist = dist;
            float vz;
            if(useRowDots){ /* world_to_view: v_view.i = (v-cam).r_i */
                vz = dx*r2[0] + dy*r2[1] + dz*r2[2];
            } else { /* camera_to_world: v_view.i = (v-t).c_i */
                vz = dx*c2[0] + dy*c2[1] + dz*c2[2];
            }
            float w = vz; /* w = v_view.z */
            if(!(w > 0.0001f) || !is_finite_f(w)) continue;
            float ratio = dist / w;
            if(!is_finite_f(ratio)) continue;
            sum += ratio; sum2 += ratio*ratio; n++;
            if(ratio < r.minRatio) r.minRatio = ratio;
            if(ratio > r.maxRatio) r.maxRatio = ratio;
        }
        r.n = n;
        if(n>0){ r.avgRatio = sum/n; float var=(sum2/n)-(r.avgRatio*r.avgRatio); r.dev=(var>0)?sqrtf(var):0.f; }
        else { r.avgRatio = 0.f; r.dev = 0.f; r.minRatio = 0.f; r.maxRatio = 0.f; }
        r.passA = (n>0 && r.avgRatio>=0.80f && r.avgRatio<=1.25f);
        r.passC = (r.minDist < 300.f);
        /* B: 4 forward variants vs mode forward */
        if (panOk) {
            for(int k=0;k<4;k++){
                float a = angDeg(fwdV[k][0],fwdV[k][1],fwdV[k][2], fwdx,fwdy,fwdz);
                if(a < r.minAng) r.minAng = a;
            }
            r.passB = (r.minAng < 5.0f);
        } else {
            r.minAng = -1.f; /* NOREAD marker */
            r.passB = false;
        }
        return r;
    };

    ModeRes wtv = evalMode("world_to_view", camA[0],camA[1],camA[2], true,  r2[0],r2[1],r2[2]);
    ModeRes ctw = evalMode("camera_to_world", camT[0],camT[1],camT[2], false, c2[0],c2[1],c2[2]);

    auto passCount = [&](const ModeRes& r)->int{ return (r.passA?1:0) + (r.passB?1:0) + (r.passC?1:0); };
    int pcW = passCount(wtv);
    int pcC = passCount(ctw);

    ModeRes* sel = NULL;
    const char* secMod = "yok";
    if (pcW >= 2) { sel = &wtv; secMod = "world_to_view"; }
    else if (pcC >= 2) { sel = &ctw; secMod = "camera_to_world"; }
    /* if both >=2 prefer wtv (first) - deterministic */

    /* D0 merkez testi secilen modun boru hattiyla */
    float merkezDx = 99999.f, merkezDy = 99999.f; bool merkezOk = false;
    if (sel && vpOk && vp.Width>0 && vp.Height>0) {
        float cxp=(float)vp.X + (float)vp.Width*0.5f;
        float cyp=(float)vp.Y + (float)vp.Height*0.5f;
        float tx = sel->cam[0] + sel->fwd[0]*200.f;
        float ty = sel->cam[1] + sel->fwd[1]*200.f;
        float tz = sel->cam[2] + sel->fwd[2]*200.f;
        float dxv = tx - sel->cam[0];
        float dyv = ty - sel->cam[1];
        float dzv = tz - sel->cam[2];
        float vvz;
        float vvx,vvy;
        if (sel == &wtv) { vvx=dxv*r0[0]+dyv*r0[1]+dzv*r0[2]; vvy=dxv*r1[0]+dyv*r1[1]+dzv*r1[2]; vvz=dxv*r2[0]+dyv*r2[1]+dzv*r2[2]; }
        else             { vvx=dxv*c0[0]+dyv*c0[1]+dzv*c0[2]; vvy=dxv*c1[0]+dyv*c1[1]+dzv*c1[2]; vvz=dxv*c2[0]+dyv*c2[1]+dzv*c2[2]; }
        /* v_clip = v_view * P (satir vektoru), v_view=(vvx,vvy,vvz,1) */
        float vc[4]; mul_row(P, vvx, vvy, vvz, 1.f, vc);
        if (vc[3] > 0.0001f && is_finite_f(vc[3])) {
            float ndcx = vc[0]/vc[3]; float ndcy = vc[1]/vc[3];
            float sx = (ndcx*0.5f+0.5f)*(float)vp.Width + (float)vp.X;
            float sy = (-ndcy*0.5f+0.5f)*(float)vp.Height + (float)vp.Y;
            if (is_finite_f(sx) && is_finite_f(sy)) { merkezDx = sx-cxp; merkezDy = sy-cyp; merkezOk = true; }
        } else {
            merkezDx = 99999.f; merkezDy = 99999.f; /* arka/clip */
        }
    } else if (!sel) {
        /* secim yok -> merkez testi yapilmaz */
        merkezDx = 99999.f; merkezDy = 99999.f;
    } else {
        merkezDx = 99999.f; merkezDy = 99999.f; /* viewport NOREAD */
    }

    bool gate = (sel != NULL) && merkezOk && (fabsf(merkezDx) < 20.f) && (fabsf(merkezDy) < 20.f);

    /* detay loglar (her mod ayri) */
    auto fmtB = [&](const ModeRes& r, char* out, size_t os){
        if(!panOk) _snprintf_s(out,os,_TRUNCATE,"NOREAD(panTilt)");
        else _snprintf_s(out,os,_TRUNCATE,"%s(minAng=%.2fdeg)", r.passB?"GECTI":"GECMEDI", r.minAng);
    };
    char bW[64], bC[64]; fmtB(wtv,bW,sizeof(bW)); fmtB(ctw,bC,sizeof(bC));

    Note("[D05c][build %s] artis_raw=%.2f (gate)", B, (double)g_d05ArtisRaw);
    logRawMP();
    Note("[D05c][build %s] camA=(%.2f,%.2f,%.2f) camT=(%.2f,%.2f,%.2f) panTilt=(%.2f,%.2f)%s",
         B, camA[0],camA[1],camA[2], camT[0],camT[1],camT[2], pan, tilt, panOk?"":" NOREAD");
    if (panOk) {
        Note("[D05c][build %s] fwdVar0=(%.3f,%.3f,%.3f) fwdVar1=(%.3f,%.3f,%.3f) fwdVar2=(%.3f,%.3f,%.3f) fwdVar3=(%.3f,%.3f,%.3f)",
             B, fwdV[0][0],fwdV[0][1],fwdV[0][2], fwdV[1][0],fwdV[1][1],fwdV[1][2], fwdV[2][0],fwdV[2][1],fwdV[2][2], fwdV[3][0],fwdV[3][1],fwdV[3][2]);
    }
    auto logMode = [&](const ModeRes& r){
        Note("[D05c][build %s] mode=%s cam=(%.2f,%.2f,%.2f) fwd=(%.3f,%.3f,%.3f) A: n=%d avgRatio=%.4f dev=%.4f minR=%.4f maxR=%.4f passA=%d | B: %s | C: minDist=%.2f passC=%d | pass=%d/3",
             B, r.name, r.cam[0],r.cam[1],r.cam[2], r.fwd[0],r.fwd[1],r.fwd[2],
             r.n, r.avgRatio, r.dev, r.minRatio, r.maxRatio, (int)r.passA,
             panOk?(r.passB?"GECTI":"GECMEDI"):"NOREAD",
             r.minDist, (int)r.passC, (r.passA?1:0)+(r.passB?1:0)+(r.passC?1:0));
        if (panOk) {
            /* her varyant acisi */
            float a0=angDeg(fwdV[0][0],fwdV[0][1],fwdV[0][2], r.fwd[0],r.fwd[1],r.fwd[2]);
            float a1=angDeg(fwdV[1][0],fwdV[1][1],fwdV[1][2], r.fwd[0],r.fwd[1],r.fwd[2]);
            float a2=angDeg(fwdV[2][0],fwdV[2][1],fwdV[2][2], r.fwd[0],r.fwd[1],r.fwd[2]);
            float a3=angDeg(fwdV[3][0],fwdV[3][1],fwdV[3][2], r.fwd[0],r.fwd[1],r.fwd[2]);
            Note("[D05c][build %s] mode=%s B_angles v0=%.2f v1=%.2f v2=%.2f v3=%.2f min=%.2f",
                 B, r.name, a0,a1,a2,a3, r.minAng);
        }
    };
    logMode(wtv);
    logMode(ctw);

    /* karar / fail-safe log */
    if (!sel) {
        logRawMP();
        Note("[D05c][build %s] FAIL no-mode-2pass -> D1 GECILMEZ. camA=(%.2f,%.2f,%.2f) camT=(%.2f,%.2f,%.2f) panTilt=(%.2f,%.2f)%s",
             B, camA[0],camA[1],camA[2], camT[0],camT[1],camT[2], pan, tilt, panOk?"":" NOREAD");
    }

    /* KANIT SATIRI (zorunlu) */
    char aW[96], cW[96], aC[96], cC[96];
    _snprintf_s(aW,sizeof(aW),_TRUNCATE,"%s(avgRatio=%.4f,n=%d)", wtv.passA?"GECTI":"GECMEDI", wtv.avgRatio, wtv.n);
    _snprintf_s(cW,sizeof(cW),_TRUNCATE,"%s(minDist=%.1f)", wtv.passC?"GECTI":"GECMEDI", wtv.minDist);
    _snprintf_s(aC,sizeof(aC),_TRUNCATE,"%s(avgRatio=%.4f,n=%d)", ctw.passA?"GECTI":"GECMEDI", ctw.avgRatio, ctw.n);
    _snprintf_s(cC,sizeof(cC),_TRUNCATE,"%s(minDist=%.1f)", ctw.passC?"GECTI":"GECMEDI", ctw.minDist);
    char bW2[80], bC2[80];
    if(panOk){ _snprintf_s(bW2,sizeof(bW2),_TRUNCATE,"%s(minAng=%.2f)", wtv.passB?"GECTI":"GECMEDI", wtv.minAng); }
    else { _snprintf_s(bW2,sizeof(bW2),_TRUNCATE,"NOREAD"); }
    if(panOk){ _snprintf_s(bC2,sizeof(bC2),_TRUNCATE,"%s(minAng=%.2f)", ctw.passB?"GECTI":"GECMEDI", ctw.minAng); }
    else { _snprintf_s(bC2,sizeof(bC2),_TRUNCATE,"NOREAD"); }

    const char* secCamStr = "NOREAD";
    char secCamBuf[64];
    if (sel) { _snprintf_s(secCamBuf,sizeof(secCamBuf),_TRUNCATE,"(%.2f,%.2f,%.2f)", sel->cam[0], sel->cam[1], sel->cam[2]); secCamStr = secCamBuf; }
    else { _snprintf_s(secCamBuf,sizeof(secCamBuf),_TRUNCATE,"(%.2f,%.2f,%.2f)", camA[0],camA[1],camA[2]); secCamStr = secCamBuf; }

    char mdx[32], mdy[32];
    if (sel && merkezOk) { _snprintf_s(mdx,sizeof(mdx),_TRUNCATE,"%.2f", merkezDx); _snprintf_s(mdy,sizeof(mdy),_TRUNCATE,"%.2f", merkezDy); }
    else { _snprintf_s(mdx,sizeof(mdx),_TRUNCATE,"NOREAD"); _snprintf_s(mdy,sizeof(mdy),_TRUNCATE,"NOREAD"); }

    Note("[D05c] A_wtv=%s B_wtv=%s C_wtv=%s A_ctw=%s B_ctw=%s C_ctw=%s sec_mod=%s secilen_konum=%s merkez_dx=%s dy=%s gate=%s",
         aW, bW2, cW, aC, bC2, cC, secMod, secCamStr, mdx, mdy, gate?"GECTI":"GECMEDI");

    /* secim kilidi (global) - D0 sonraki adimlar icin */
    if (sel && gate) {
        g_d05_meRefOk = g_d05_meRefOk; /* no-op, sadece durum korunur */
        /* Not: secilen mod/cam globali mevcut kodda yok; D05c logu kanit. */
    }

    g_d0c5done = true;
    g_d05cLogged = true;
}


static void fazd05c_v3(void)
{
    if (g_d05cv3done) return;
    if (!g_d05aLogged || !g_d05ArtisOk) return;
    if (!g_c2done) return;
    const char* B = g_d05Build[0] ? g_d05Build : "?";
    uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
    if (!base) {
        Note("[D05cv3][build %s] base=NOREAD gate=GECMEDI", B);
        g_d05cv3done = true; return;
    }

    /* --- BOLUM 1: matViewProj pointer slotu @ acknex_base + 0x252184 (EV+0xA14) --- */
    uint32_t vpPtr = rd32(base + 0x252184);
    Mat4 VP={};
    bool vpMatOk = mat4_read(vpPtr, VP);

    /* 10 kare arasi iki okuma (degisim kontrolu) - tek atim: fazlar */
    static int s_v3frame = 0;
    static Mat4 s_vp0 = {}; static bool s_vp0ok = false;
    static uint32_t s_vpPtr0 = 0;
    s_v3frame++;
    if (s_v3frame == 1) { s_vp0 = VP; s_vp0ok = vpMatOk; s_vpPtr0 = vpPtr; return; } /* ilk ornek */
    if (s_v3frame < 10) return; /* 10 kare bekle */
    /* 10. kare: ikinci okuma */
    Mat4 VP1 = VP; bool vp1Ok = vpMatOk;

    auto finiteMat = [&](const Mat4& M)->bool{
        for(int i=0;i<16;i++) if(!is_finite_f(M.m[i])) return false; return true;
    };
    auto matDiff = [&](const Mat4& A, const Mat4& B)->float{
        float s=0; for(int i=0;i<16;i++){ float d=A.m[i]-B.m[i]; s+=d*d; } return sqrtf(s);
    };
    auto logMat16 = [&](const char* name, uint32_t ptr, bool ok, const Mat4& M){
        if(!ok){ Note("[D05cv3][build %s] %s ptr=0x%08X NOREAD/UNMAPPED", B, name, (unsigned)ptr); return; }
        char b1[256],b2[256],b3[256],b4[256];
        _snprintf_s(b1,sizeof(b1),_TRUNCATE,"%.6f,%.6f,%.6f,%.6f",M.m[0],M.m[1],M.m[2],M.m[3]);
        _snprintf_s(b2,sizeof(b2),_TRUNCATE,"%.6f,%.6f,%.6f,%.6f",M.m[4],M.m[5],M.m[6],M.m[7]);
        _snprintf_s(b3,sizeof(b3),_TRUNCATE,"%.6f,%.6f,%.6f,%.6f",M.m[8],M.m[9],M.m[10],M.m[11]);
        _snprintf_s(b4,sizeof(b4),_TRUNCATE,"%.6f,%.6f,%.6f,%.6f",M.m[12],M.m[13],M.m[14],M.m[15]);
        Note("[D05cv3][build %s] %s ptr=0x%08X row0=[%s] row1=[%s] row2=[%s] row3=[%s]", B, name, (unsigned)ptr, b1,b2,b3,b4);
    };

    /* V/P da oku (bolum 2 ve rapor icin) */
    uint32_t matVptr = rd32(base + 0x252174);
    uint32_t matPptr = rd32(base + 0x25217C);
    Mat4 V={}, P={}; bool vOk = mat4_read(matVptr,V); bool pOk = mat4_read(matPptr,P);
    D3DVIEWPORT9 vp={}; bool vpOk=false;
    if (g_dev9) { __try { vpOk = SUCCEEDED(g_dev9->GetViewport(&vp)); } __except(EXCEPTION_EXECUTE_HANDLER) { vpOk=false; } }

    /* kameralar (bolum 2) */
    float camA[3]={0,0,0}, camT[3]={0,0,0};
    float r0[3]={0,0,0},r1[3]={0,0,0},r2[3]={0,0,0}, c0[3]={0,0,0},c1[3]={0,0,0},c2[3]={0,0,0};
    if (vOk) {
        cam_from_view_row(V, camA);
        camT[0]=V.m[12]; camT[1]=V.m[13]; camT[2]=V.m[14];
        r0[0]=V.m[0]; r0[1]=V.m[1]; r0[2]=V.m[2];
        r1[0]=V.m[4]; r1[1]=V.m[5]; r1[2]=V.m[6];
        r2[0]=V.m[8]; r2[1]=V.m[9]; r2[2]=V.m[10];
        c0[0]=V.m[0]; c0[1]=V.m[4]; c0[2]=V.m[8];
        c1[0]=V.m[1]; c1[1]=V.m[5]; c1[2]=V.m[9];
        c2[0]=V.m[2]; c2[1]=V.m[6]; c2[2]=V.m[10];
    }

    /* pan/tilt ham */
    uint32_t viewAnchor = view_anchor(base);
    int32_t panI=0, tiltI=0; bool panOk=false;
    if (viewAnchor) { __try { sread((uint8_t*)(uintptr_t)viewAnchor+0x34,&panI,4); sread((uint8_t*)(uintptr_t)viewAnchor+0x38,&tiltI,4); panOk=true; } __except(EXCEPTION_EXECUTE_HANDLER){ panOk=false; } }
    float panRaw=(float)panI, tiltRaw=(float)tiltI;
    const float D2R=0.0174532925f;

    auto dot3 = [&](float ax,float ay,float az,float bx,float by,float bz)->float{ return ax*bx+ay*by+az*bz; };
    auto len3 = [&](float ax,float ay,float az)->float{ return sqrtf(ax*ax+ay*ay+az*az); };
    auto angDeg3 = [&](float ax,float ay,float az,float bx,float by,float bz)->float{
        float la=len3(ax,ay,az), lb=len3(bx,by,bz); if(!(la>0.0001f)||!(lb>0.0001f)) return 9999.f;
        float d=dot3(ax,ay,az,bx,by,bz)/(la*lb); if(d>1.f)d=1.f; if(d<-1.f)d=-1.f; return acosf(d)*57.2957795f;
    };

    Note("[D05cv3][build %s] === BASLA === artis_raw=%.2f base=0x%p", B, (double)g_d05ArtisRaw, (void*)base);
    logMat16("VP0(252184)", vpPtr, s_vp0ok, s_vp0);
    logMat16("VP1(252184,+10f)", vpPtr, vp1Ok, VP1);
    logMat16("V(243F7C)", matVptr, vOk, V);
    logMat16("P(243F84)", matPptr, pOk, P);

    bool vp0Finite = s_vp0ok && finiteMat(s_vp0);
    bool vp1Finite = vp1Ok && finiteMat(VP1);
    float vpDiff = (vp0Finite && vp1Finite) ? matDiff(s_vp0, VP1) : -1.f;
    bool vpM15Zero = vp0Finite && (fabsf(s_vp0.m[15]) < 0.001f);
    bool vpPersp = vp0Finite && (fabsf(s_vp0.m[11]) > 0.5f || fabsf(s_vp0.m[14]) > 0.5f); /* tipik perspektif izleri */
    Note("[D05cv3][build %s] VP finite0=%d finite1=%d m15_zero=%d persp_pattern=%d diff_10f=%.6f",
         B,(int)vp0Finite,(int)vp1Finite,(int)vpM15Zero,(int)vpPersp, vpDiff);

    /* viewport / screen center */
    float cxp=0,cyp=0; if(vpOk){ cxp=(float)vp.X+(float)vp.Width*0.5f; cyp=(float)vp.Y+(float)vp.Height*0.5f; }
    else { Note("[D05cv3][build %s] viewport=NOREAD", B); }

    struct ProjStat { int n; int onScreen; float avgRatio; float minR; float maxR; float dev; float maxJump; };
    auto projStat = [&](const Mat4& M, bool rowMul, float camx,float camy,float camz)->ProjStat{
        ProjStat s{}; s.minR=999999.f; s.maxR=-999999.f; s.maxJump=0.f;
        float sum=0,sum2=0; int n=0,on=0;
        for(int i=0;i<g_candN && i<64;i++){
            FazcCand& cnd=g_cands[i];
            float dx=cnd.tx-camx, dy=cnd.ty-camy, dz=cnd.tz-camz;
            float dist=sqrtf(dx*dx+dy*dy+dz*dz);
            if(!(dist>0.01f)||!is_finite_f(dist)) continue;
            float vv[4], vc[4];
            if(rowMul){ mul_row(M,cnd.tx,cnd.ty,cnd.tz,1.f,vc); /* VP: direct world->clip */ (void)vv; }
            else { mul_col(M,cnd.tx,cnd.ty,cnd.tz,1.f,vc); (void)vv; }
            float w = vc[3];
            if(!(w>0.0001f)||!is_finite_f(w)) continue;
            float ratio = dist / w;
            if(!is_finite_f(ratio)) continue;
            sum+=ratio; sum2+=ratio*ratio; n++;
            if(ratio<s.minR) s.minR=ratio; if(ratio>s.maxR) s.maxR=ratio;
            if(vpOk){
                float ndcx=vc[0]/w, ndcy=vc[1]/w;
                float sx=(ndcx*0.5f+0.5f)*(float)vp.Width + (float)vp.X;
                float sy=(-ndcy*0.5f+0.5f)*(float)vp.Height + (float)vp.Y;
                if(is_finite_f(sx)&&is_finite_f(sy) && sx>= (float)vp.X-50 && sx <= (float)vp.X+(float)vp.Width+50 && sy >= (float)vp.Y-50 && sy <= (float)vp.Y+(float)vp.Height+50) on++;
            }
        }
        s.n=n; s.onScreen=on;
        if(n>0){ s.avgRatio=sum/n; float var=(sum2/n)-(s.avgRatio*s.avgRatio); s.dev=(var>0)?sqrtf(var):0.f; }
        if(s.minR==999999.f){ s.minR=0; s.maxR=0; }
        return s;
    };

    /* BOLUM 1 degerlendirme */
    bool v1pass = false; float v1avg=0; int v1gecen=0; const char* v1best="none";
    if (vp0Finite && vpOk) {
        ProjStat rowA = projStat(s_vp0,true,  camA[0],camA[1],camA[2]);
        ProjStat colA = projStat(s_vp0,false, camA[0],camA[1],camA[2]);
        ProjStat rowT = projStat(s_vp0,true,  camT[0],camT[1],camT[2]);
        ProjStat colT = projStat(s_vp0,false, camT[0],camT[1],camT[2]);
        Note("[D05cv3][build %s] V1 rowMul camA: n=%d on=%d avgRatio=%.4f dev=%.4f minR=%.4f maxR=%.4f", B, rowA.n,rowA.onScreen,rowA.avgRatio,rowA.dev,rowA.minR,rowA.maxR);
        Note("[D05cv3][build %s] V1 colMul camA: n=%d on=%d avgRatio=%.4f dev=%.4f minR=%.4f maxR=%.4f", B, colA.n,colA.onScreen,colA.avgRatio,colA.dev,colA.minR,colA.maxR);
        Note("[D05cv3][build %s] V1 rowMul camT: n=%d on=%d avgRatio=%.4f dev=%.4f minR=%.4f maxR=%.4f", B, rowT.n,rowT.onScreen,rowT.avgRatio,rowT.dev,rowT.minR,rowT.maxR);
        Note("[D05cv3][build %s] V1 colMul camT: n=%d on=%d avgRatio=%.4f dev=%.4f minR=%.4f maxR=%.4f", B, colT.n,colT.onScreen,colT.avgRatio,colT.dev,colT.minR,colT.maxR);
        /* hareket/sicrama: iki VP ornegi ile ayni adaylarin ekran farki */
        auto jumpCheck = [&](const Mat4& M0,const Mat4& M1,bool rowMul)->float{
            float maxJ=0; if(!vp0Finite||!vp1Finite||!vpOk) return -1.f;
            for(int i=0;i<g_candN && i<64;i++){
                FazcCand& cnd=g_cands[i]; float vc0[4],vc1[4];
                if(rowMul){ mul_row(M0,cnd.tx,cnd.ty,cnd.tz,1.f,vc0); mul_row(M1,cnd.tx,cnd.ty,cnd.tz,1.f,vc1); }
                else { mul_col(M0,cnd.tx,cnd.ty,cnd.tz,1.f,vc0); mul_col(M1,cnd.tx,cnd.ty,cnd.tz,1.f,vc1); }
                if(!(vc0[3]>0.0001f)||!(vc1[3]>0.0001f)) continue;
                float sx0=(vc0[0]/vc0[3]*0.5f+0.5f)*(float)vp.Width+(float)vp.X;
                float sy0=(-vc0[1]/vc0[3]*0.5f+0.5f)*(float)vp.Height+(float)vp.Y;
                float sx1=(vc1[0]/vc1[3]*0.5f+0.5f)*(float)vp.Width+(float)vp.X;
                float sy1=(-vc1[1]/vc1[3]*0.5f+0.5f)*(float)vp.Height+(float)vp.Y;
                float j=sqrtf((sx1-sx0)*(sx1-sx0)+(sy1-sy0)*(sy1-sy0)); if(j>maxJ) maxJ=j;
            }
            return maxJ;
        };
        float jumpRow = jumpCheck(s_vp0,VP1,true);
        float jumpCol = jumpCheck(s_vp0,VP1,false);
        Note("[D05cv3][build %s] V1 jump rowMul=%.2fpx colMul=%.2fpx (10f arasi)", B, jumpRow, jumpCol);

        /* secim */
        struct Cand { const char* name; ProjStat s; float jump; };
        Cand cands[4] = { {"rowMul",rowA,jumpRow}, {"colMul",colA,jumpCol}, {"rowMul(camT)",rowT,jumpRow}, {"colMul(camT)",colT,jumpCol} };
        for(int i=0;i<4;i++){
            bool pass = (cands[i].s.n>0 && cands[i].s.avgRatio>=0.80f && cands[i].s.avgRatio<=1.25f && cands[i].s.onScreen>5 && cands[i].jump>=0.f && cands[i].jump < 80.f);
            if(pass){ v1pass=true; v1avg=cands[i].s.avgRatio; v1gecen=cands[i].s.onScreen; v1best=cands[i].name; break; }
        }
        if(!v1pass){
            /* rapor icin en iyi (avgRatio 1.0'a en yakin, n>0) */
            float bestD=1e9; for(int i=0;i<4;i++){ if(cands[i].s.n>0){ float d=fabsf(cands[i].s.avgRatio-1.0f); if(d<bestD){bestD=d; v1avg=cands[i].s.avgRatio; v1gecen=cands[i].s.onScreen; v1best=cands[i].name;} } }
        }
        Note("[D05cv3][build %s] V1 secim=%s pass=%d avgRatio=%.4f gecen=%d", B, v1best, (int)v1pass, v1avg, v1gecen);
    } else {
        Note("[D05cv3][build %s] V1 atlandi vp0Finite=%d vpOk=%d", B,(int)vp0Finite,(int)vpOk);
    }
    /* BOLUM 2 — eksen permutasyonu (yalniz BOLUM 1 gecmezse) */
    struct CombRes { const char* permName; const char* camName; int sign; float avgRatio; float dev; float minR; float maxR; int n; int onScreen; float cam[3]; float e0[3]; float e1[3]; float e2[3]; };
    CombRes best[3]; for(int i=0;i<3;i++){ best[i].avgRatio=9999; best[i].dev=0; best[i].n=0; best[i].onScreen=0; best[i].permName="none"; best[i].camName="none"; best[i].sign=1; best[i].minR=0; best[i].maxR=0; best[i].cam[0]=best[i].cam[1]=best[i].cam[2]=0; best[i].e0[0]=best[i].e0[1]=best[i].e0[2]=0; best[i].e1[0]=best[i].e1[1]=best[i].e1[2]=0; best[i].e2[0]=best[i].e2[1]=best[i].e2[2]=0; }
    bool v2pass = false; float v2avg=0; int v2gecen=0; const char* v2bestName="none"; const char* v2camName="none"; const char* v2perm="none"; int v2sign=1;
    float v2selCam[3]={0,0,0}; float v2selFwd[3]={0,0,0}; float v2selE0[3]={0,0,0}; float v2selE1[3]={0,0,0}; float v2selE2[3]={0,0,0};

    if (!v1pass && vOk && pOk) {
        /* eksenler: a=r0,b=r1,c=r2 (row vektorleri). Ayrica ca,cb,cc log icin */
        const float* A=r0; const float* C1=r1; const float* C2=r2;
        const float* perms[6][3] = { {A,C1,C2},{A,C2,C1},{C1,A,C2},{C1,C2,A},{C2,A,C1},{C2,C1,A} };
        const char* permNames[6] = { "r0,r1,r2","r0,r2,r1","r1,r0,r2","r1,r2,r0","r2,r0,r1","r2,r1,r0" };
        struct CamDef { const char* name; float p[3]; };
        CamDef cams[2] = { {"camA",{camA[0],camA[1],camA[2]}}, {"t",{camT[0],camT[1],camT[2]}} };
        int signs[2] = {1, -1};

        /* tum 24'u degerlendir, en iyi 3'u tut */
        for(int pi=0; pi<6; pi++){
            for(int ci=0; ci<2; ci++){
                for(int si=0; si<2; si++){
                    const float* e0=perms[pi][0]; const float* e1=perms[pi][1]; const float* e2=perms[pi][2];
                    float camx=cams[ci].p[0], camy=cams[ci].p[1], camz=cams[ci].p[2];
                    int sg = signs[si];
                    float sum=0,sum2=0; int n=0,on=0; float minR=999999.f,maxR=-999999.f;
                    for(int i=0;i<g_candN && i<64;i++){
                        FazcCand& cnd=g_cands[i];
                        float dx=cnd.tx-camx, dy=cnd.ty-camy, dz=cnd.tz-camz;
                        float dist=sqrtf(dx*dx+dy*dy+dz*dz);
                        if(!(dist>0.01f)||!is_finite_f(dist)) continue;
                        float vx = dx*e0[0]+dy*e0[1]+dz*e0[2];
                        float vy = dx*e1[0]+dy*e1[1]+dz*e1[2];
                        float vz = (float)sg * (dx*e2[0]+dy*e2[1]+dz*e2[2]);
                        float w = vz; /* w = v_view.z */
                        if(!(w>0.0001f)||!is_finite_f(w)) continue;
                        float vc[4]; mul_row(P, vx,vy,vz,1.f, vc);
                        if(!(vc[3]>0.0001f)||!is_finite_f(vc[3])) continue;
                        float ratio = dist / w;
                        if(!is_finite_f(ratio)) continue;
                        sum+=ratio; sum2+=ratio*ratio; n++;
                        if(ratio<minR) minR=ratio; if(ratio>maxR) maxR=ratio;
                        if(vpOk){
                            float ndcx=vc[0]/vc[3], ndcy=vc[1]/vc[3];
                            float sx=(ndcx*0.5f+0.5f)*(float)vp.Width+(float)vp.X;
                            float sy=(-ndcy*0.5f+0.5f)*(float)vp.Height+(float)vp.Y;
                            if(is_finite_f(sx)&&is_finite_f(sy) && sx>= (float)vp.X-50 && sx <= (float)vp.X+(float)vp.Width+50 && sy >= (float)vp.Y-50 && sy <= (float)vp.Y+(float)vp.Height+50) on++;
                        }
                    }
                    CombRes cr{};
                    cr.permName=permNames[pi]; cr.camName=cams[ci].name; cr.sign=sg;
                    cr.n=n; cr.onScreen=on; cr.minR=(minR==999999.f?0:minR); cr.maxR=(maxR==-999999.f?0:maxR);
                    cr.cam[0]=camx; cr.cam[1]=camy; cr.cam[2]=camz;
                    cr.e0[0]=e0[0];cr.e0[1]=e0[1];cr.e0[2]=e0[2];
                    cr.e1[0]=e1[0];cr.e1[1]=e1[1];cr.e1[2]=e1[2];
                    cr.e2[0]=e2[0];cr.e2[1]=e2[1];cr.e2[2]=e2[2];
                    if(n>0){ cr.avgRatio=sum/n; float var=(sum2/n)-(cr.avgRatio*cr.avgRatio); cr.dev=(var>0)?sqrtf(var):0.f; }
                    else { cr.avgRatio=9999; cr.dev=0; }
                    /* score: avgRatio 1.0'a yakinlik, sonra onScreen */
                    float score = (n>0) ? fabsf(cr.avgRatio - 1.0f) : 9999.f;
                    /* insert into top3 if better */
                    for(int k=0;k<3;k++){
                        float bk = (best[k].n>0)?fabsf(best[k].avgRatio-1.0f):9999.f;
                        bool better = (score < bk) || (fabsf(score-bk)<0.0001f && cr.onScreen > best[k].onScreen);
                        if(better){
                            for(int m=2;m>k;m--) best[m]=best[m-1];
                            best[k]=cr; break;
                        }
                    }
                }
            }
        }

        /* log top3 */
        for(int k=0;k<3;k++){
            CombRes& b = best[k];
            Note("[D05cv3][build %s] V2 top%d perm=%s cam=%s sign=%+d n=%d on=%d avgRatio=%.4f dev=%.4f minR=%.4f maxR=%.4f cam=(%.2f,%.2f,%.2f) e2=(%.4f,%.4f,%.4f)",
                 B, k+1, b.permName, b.camName, b.sign, b.n, b.onScreen, b.avgRatio, b.dev, b.minR, b.maxR, b.cam[0],b.cam[1],b.cam[2], b.e2[0],b.e2[1],b.e2[2]);
        }

        /* en iyi kabul */
        CombRes& b0 = best[0];
        if (b0.n>0 && b0.avgRatio>=0.80f && b0.avgRatio<=1.25f && b0.onScreen>5) {
            v2pass = true; v2avg=b0.avgRatio; v2gecen=b0.onScreen; v2bestName="ok"; v2camName=b0.camName; v2perm=b0.permName; v2sign=b0.sign;
            v2selCam[0]=b0.cam[0]; v2selCam[1]=b0.cam[1]; v2selCam[2]=b0.cam[2];
            /* forward = e2 * sign (derinlik ekseni) */
            v2selE0[0]=b0.e0[0]; v2selE0[1]=b0.e0[1]; v2selE0[2]=b0.e0[2];
            v2selE1[0]=b0.e1[0]; v2selE1[1]=b0.e1[1]; v2selE1[2]=b0.e1[2];
            v2selE2[0]=(float)b0.sign*b0.e2[0]; v2selE2[1]=(float)b0.sign*b0.e2[1]; v2selE2[2]=(float)b0.sign*b0.e2[2];
            v2selFwd[0]=v2selE2[0]; v2selFwd[1]=v2selE2[1]; v2selFwd[2]=v2selE2[2];
        } else {
            v2avg = (b0.n>0)?b0.avgRatio:0; v2gecen=b0.onScreen; v2bestName="yok"; v2camName=b0.camName; v2perm=b0.permName; v2sign=b0.sign;
        }
        Note("[D05cv3][build %s] V2 secim pass=%d avg=%.4f gecen=%d cam=%s perm=%s sign=%+d", B,(int)v2pass,v2avg,v2gecen,v2camName,v2perm,v2sign);
    } else if (v1pass) {
        Note("[D05cv3][build %s] V2 atlandi (V1 gecti)", B);
    } else {
        Note("[D05cv3][build %s] V2 atlandi vOk=%d pOk=%d", B,(int)vOk,(int)pOk);
    }

    /* BOLUM 3 — pan/tilt birimi */
    const char* panBirim = "NOREAD";
    float panRadAng=9999.f, panDegAng=9999.f;
    float panAsRad = panRaw / 1024.f;  /* yorum 1: /1024 radyan */
    float tiltAsRad = tiltRaw / 1024.f;
    float panAsDeg = panRaw / 1024.f;  /* yorum 2: /1024 derece -> radyana cevir */
    float tiltAsDeg = tiltRaw / 1024.f;
    float panRad_rad = panAsRad;
    float tiltRad_rad = tiltAsRad;
    float panDeg_rad = panAsDeg * D2R;
    float tiltDeg_rad = tiltAsDeg * D2R;

    /* kazanan ileri eksen */
    float winFwd[3] = {0,0,0}; bool hasWinFwd=false; const char* winFwdName="yok";
    if (v2pass) { winFwd[0]=v2selFwd[0]; winFwd[1]=v2selFwd[1]; winFwd[2]=v2selFwd[2]; hasWinFwd=true; winFwdName="v2_e2"; }
    else if (vOk) { winFwd[0]=r2[0]; winFwd[1]=r2[1]; winFwd[2]=r2[2]; hasWinFwd=true; winFwdName="r2(fallback)"; }

    auto minAngForInterp = [&](float pr,float tr, float fwdx,float fwdy,float fwdz)->float{
        float cp=cosf(pr), sp=sinf(pr), ct=cosf(tr), st=sinf(tr);
        float v[4][3] = { {sp*ct,cp*ct,st}, {sp*ct,cp*ct,-st}, {sp*(-ct),cp*(-ct),st}, {sp*(-ct),cp*(-ct),-st} };
        float best=9999.f; for(int k=0;k<4;k++){ float a=angDeg3(v[k][0],v[k][1],v[k][2],fwdx,fwdy,fwdz); if(a<best) best=a; } return best;
    };

    if (panOk && hasWinFwd) {
        panRadAng = minAngForInterp(panRad_rad, tiltRad_rad, winFwd[0],winFwd[1],winFwd[2]);
        panDegAng = minAngForInterp(panDeg_rad, tiltDeg_rad, winFwd[0],winFwd[1],winFwd[2]);
        panBirim = (panDegAng <= panRadAng) ? "deg" : "rad";
        Note("[D05cv3][build %s] panTilt ham=(%ld,%ld) /1024=(%.4f,%.4f)", B, (long)panI,(long)tiltI, panRaw/1024.f, tiltRaw/1024.f);
        Note("[D05cv3][build %s] yorumRAD(/1024 rad): pan=%.4f rad tilt=%.4f rad minAng=%.2fdeg (fwd=%s)", B, panRad_rad, tiltRad_rad, panRadAng, winFwdName);
        Note("[D05cv3][build %s] yorumDEG(/1024 deg->rad): pan=%.4f rad tilt=%.4f rad minAng=%.2fdeg (fwd=%s)", B, panDeg_rad, tiltDeg_rad, panDegAng, winFwdName);
        Note("[D05cv3][build %s] pan_birim=%s (kucuk olan)", B, panBirim);
    } else {
        Note("[D05cv3][build %s] panTilt ham=NOREAD panOk=%d hasWinFwd=%d", B,(int)panOk,(int)hasWinFwd);
        panBirim = "NOREAD";
    }

    /* Merkez testi (kazanan yol) */
    float merkezDx=99999.f, merkezDy=99999.f; bool merkezOk=false;
    if (v1pass && vp0Finite && vpOk) {
        /* V1 kazandi: VP matrisi ile merkez testi. Kamera pozisyonu olarak camA kullan (dist referansi) */
        float cxp2=(float)vp.X+(float)vp.Width*0.5f; float cyp2=(float)vp.Y+(float)vp.Height*0.5f;
        /* "cam'i boru hattindan gecir" -> cam + forward*200 projekte et. Forward'u V'den al (r2) */
        float fwdx=r2[0], fwdy=r2[1], fwdz=r2[2];
        float tx=camA[0]+fwdx*200.f, ty=camA[1]+fwdy*200.f, tz=camA[2]+fwdz*200.f;
        float vc[4]; mul_row(s_vp0, tx,ty,tz,1.f, vc);
        if(vc[3]>0.0001f && is_finite_f(vc[3])){
            float sx=(vc[0]/vc[3]*0.5f+0.5f)*(float)vp.Width+(float)vp.X;
            float sy=(-vc[1]/vc[3]*0.5f+0.5f)*(float)vp.Height+(float)vp.Y;
            if(is_finite_f(sx)&&is_finite_f(sy)){ merkezDx=sx-cxp2; merkezDy=sy-cyp2; merkezOk=true; }
        }
        Note("[D05cv3][build %s] V1 merkez (rowMul,camA+r2*200) sx-sy merkezDx=%.2f merkezDy=%.2f ok=%d", B, merkezDx, merkezDy, (int)merkezOk);
    } else if (v2pass && vpOk && pOk) {
        float cxp2=(float)vp.X+(float)vp.Width*0.5f; float cyp2=(float)vp.Y+(float)vp.Height*0.5f;
        float tx=v2selCam[0]+v2selFwd[0]*200.f, ty=v2selCam[1]+v2selFwd[1]*200.f, tz=v2selCam[2]+v2selFwd[2]*200.f;
        float dxv=tx-v2selCam[0], dyv=ty-v2selCam[1], dzv=tz-v2selCam[2];
        float vvx=dxv*v2selE0[0]+dyv*v2selE0[1]+dzv*v2selE0[2];
        float vvy=dxv*v2selE1[0]+dyv*v2selE1[1]+dzv*v2selE1[2];
        float vvz=dxv*v2selE2[0]+dyv*v2selE2[1]+dzv*v2selE2[2];
        float vc[4]; mul_row(P, vvx,vvy,vvz,1.f, vc);
        if(vc[3]>0.0001f && is_finite_f(vc[3])){
            float sx=(vc[0]/vc[3]*0.5f+0.5f)*(float)vp.Width+(float)vp.X;
            float sy=(-vc[1]/vc[3]*0.5f+0.5f)*(float)vp.Height+(float)vp.Y;
            if(is_finite_f(sx)&&is_finite_f(sy)){ merkezDx=sx-cxp2; merkezDy=sy-cyp2; merkezOk=true; }
        }
        Note("[D05cv3][build %s] V2 merkez (sel) merkezDx=%.2f merkezDy=%.2f ok=%d", B, merkezDx, merkezDy, (int)merkezOk);
    }

    bool gate = (v1pass || v2pass) && merkezOk && (fabsf(merkezDx) < 20.f) && (fabsf(merkezDy) < 20.f);
    /* BOLUM 1 gecti ama merkez gecmedi -> gate yine GECMEDI (spec: merkez <20px) */
    if ((v1pass || v2pass) && (!merkezOk || fabsf(merkezDx)>=20.f || fabsf(merkezDy)>=20.f)) {
        Note("[D05cv3][build %s] UYARI: projeksiyon gecti ama merkez testi gecmedi dx=%.2f dy=%.2f", B, merkezDx, merkezDy);
    }

    /* KANIT SATIRI */
    char mdx[32], mdy[32];
    if(merkezOk){ _snprintf_s(mdx,sizeof(mdx),_TRUNCATE,"%.2f",merkezDx); _snprintf_s(mdy,sizeof(mdy),_TRUNCATE,"%.2f",merkezDy); }
    else { _snprintf_s(mdx,sizeof(mdx),_TRUNCATE,"NOREAD"); _snprintf_s(mdy,sizeof(mdy),_TRUNCATE,"NOREAD"); }

    Note("[D05cv3] v1_gate=%s v1_avg=%.4f v1_gecen=%d v2_en_iyi=%s v2_avg=%.4f v2_gecen=%d v2_kamera=%s v2_perm=%s v2_isaret=%+d merkez_dx=%s dy=%s pan_birim=%s gate=%s",
         v1pass?"GECTI":"GECMEDI", v1avg, v1gecen,
         v2bestName, v2avg, v2gecen, v2camName, v2perm, v2sign,
         mdx, mdy, panBirim, gate?"GECTI":"GECMEDI");

    g_d05cv3done = true;
}


static void fazd05d(void)
{
    if (g_d05ddone) return;
    if (!g_d05aLogged || !g_d05ArtisOk) return;
    if (!g_c2done) return;
    const char* B = g_d05Build[0] ? g_d05Build : "?";
    uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
    if (!base) { Note("[D05d][build %s] base=NOREAD gate=GECMEDI", B); g_d05ddone=true; return; }

    /* iki kare ornegi (D icin degisim kontrolu) */
    static int s_d4frame = 0;
    static Mat4 s_d4snap0[8]; static uint32_t s_d4snapOff[8]; static int s_d4snapN = 0;
    static bool s_d4snapReady = false;

    /* ortak okumalar */
    uint32_t matVptr = rd32(base + 0x252174);
    uint32_t matPptr = rd32(base + 0x25217C);
    Mat4 V={}, P={}; bool vOk = mat4_read(matVptr,V); bool pOk = mat4_read(matPptr,P);
    D3DVIEWPORT9 vp={}; bool vpOk=false;
    if (g_dev9) { __try { vpOk = SUCCEEDED(g_dev9->GetViewport(&vp)); } __except(EXCEPTION_EXECUTE_HANDLER) { vpOk=false; } }
    float cxp=0,cyp=0; if(vpOk){ cxp=(float)vp.X+(float)vp.Width*0.5f; cyp=(float)vp.Y+(float)vp.Height*0.5f; }

    /* fazb_resolve gerekir */
    fazb_resolve();
    uint32_t viewAnchor = view_anchor(base);

    auto finiteMat = [&](const Mat4& M)->bool{ for(int i=0;i<16;i++) if(!is_finite_f(M.m[i])) return false; return true; };

    /* ===== A) Sabit nokta pozisyon esleme ===== */
    struct RefCand { void* ent; float tx,ty,tz; int entPosOfs; int32_t ix,iy,iz; bool ok; float sx,sy; bool hasScr; float retVal; };
    RefCand refs[64]; int refN=0; int matchCount=0; int entPosFound = -1;
    for(int i=0;i<g_candN && i<64;i++){
        FazcCand& cnd = g_cands[i];
        RefCand rc{}; rc.ent=cnd.ent; rc.tx=cnd.tx; rc.ty=cnd.ty; rc.tz=cnd.tz; rc.entPosOfs=-1; rc.ok=false; rc.hasScr=false; rc.sx=0; rc.sy=0; rc.retVal=0;
        /* +3DC float uclusu */
        float fx=0,fy=0,fz=0; bool fOk=false;
        __try { fx = *(float*)((uint8_t*)cnd.ent + 0x3DC); fy = *(float*)((uint8_t*)cnd.ent + 0x3E0); fz = *(float*)((uint8_t*)cnd.ent + 0x3E4); fOk = is_finite_f(fx)&&is_finite_f(fy)&&is_finite_f(fz); } __except(EXCEPTION_EXECUTE_HANDLER){ fOk=false; }
        if (fOk) {
            int32_t txi = (int32_t)(fx * 1024.0f);
            int32_t tyi = (int32_t)(fy * 1024.0f);
            int32_t tzi = (int32_t)(fz * 1024.0f);
            /* 4 hizali int32 uclusu tara */
            for(int off=0; off+12 <= 0x400; off+=4){
                int32_t v0=0,v1=0,v2=0; bool rOk=true;
                __try { v0=*(int32_t*)((uint8_t*)cnd.ent+off); v1=*(int32_t*)((uint8_t*)cnd.ent+off+4); v2=*(int32_t*)((uint8_t*)cnd.ent+off+8); } __except(EXCEPTION_EXECUTE_HANDLER){ rOk=false; }
                if(!rOk) continue;
                if (abs(v0-txi)<=4 && abs(v1-tyi)<=4 && abs(v2-tzi)<=4) {
                    rc.entPosOfs = off; rc.ix=v0; rc.iy=v1; rc.iz=v2; rc.ok=true; matchCount++; if(entPosFound<0) entPosFound=off; break;
                }
            }
        }
        refs[refN++] = rc;
    }
    Note("[D05d][build %s] A_eslesme=%d ENT_POS=0x%X refN=%d", B, matchCount, (entPosFound>=0?(unsigned)entPosFound:0u), refN);

    /* ===== B) Motor hakemi ===== */
    int hakemN = 0;
    if (g_vec_to_screen && viewAnchor) {
        for(int i=0;i<refN;i++){
            if(!refs[i].ok) continue;
            Vec3 v = {0,0,0};
            /* ENT_POS'taki sabit nokta degerleri kopyala (ham int32 bytes) */
            __try {
                memcpy(&v, (void*)((uint8_t*)refs[i].ent + refs[i].entPosOfs), 12);
            } __except(EXCEPTION_EXECUTE_HANDLER) { continue; }
            Vec3* ret = NULL;
            bool callOk=false;
            __try { ret = g_vec_to_screen(&v, (void*)(uintptr_t)viewAnchor); callOk=true; } __except(EXCEPTION_EXECUTE_HANDLER) { callOk=false; }
            if(!callOk) {
                Note("[D05d][build %s] B call CRASH ent=%p ofs=0x%X", B, refs[i].ent, (unsigned)refs[i].entPosOfs);
                continue;
            }
            float sx=v.x, sy=v.y;
            bool finite = is_finite_f(sx) && is_finite_f(sy);
            bool inScr = finite && vpOk && sx >= (float)vp.X-50.f && sx <= (float)vp.X+(float)vp.Width+50.f && sy >= (float)vp.Y-50.f && sy <= (float)vp.Y+(float)vp.Height+50.f;
            refs[i].sx=sx; refs[i].sy=sy; refs[i].hasScr = inScr;
            refs[i].retVal = (ret==NULL)?0.f:1.f;
            if (inScr) hakemN++;
            Note("[D05d][build %s] B ornek ent=%p ofs=0x%X ret=%p scr=(%.2f,%.2f) finite=%d inScr=%d", B, refs[i].ent, (unsigned)refs[i].entPosOfs, (void*)ret, sx,sy,(int)finite,(int)inScr);
        }
    } else {
        Note("[D05d][build %s] B_hakem=NOREAD vec_to_screen=%p viewAnchor=0x%08X", B, (void*)g_vec_to_screen, (unsigned)viewAnchor);
    }
    Note("[D05d][build %s] B_hakem=%d", B, hakemN);
    /* ===== C) Kombinasyon puanlama (hakem varsa) ===== */
    struct D4Comb { const char* permName; const char* camName; int sign; const char* layout; float avgErr; int n; float cam[3]; };
    /* 48 combo */
    float r0[3]={0,0,0},r1v[3]={0,0,0},r2[3]={0,0,0};
    if(vOk){ r0[0]=V.m[0]; r0[1]=V.m[1]; r0[2]=V.m[2]; r1v[0]=V.m[4]; r1v[1]=V.m[5]; r1v[2]=V.m[6]; r2[0]=V.m[8]; r2[1]=V.m[9]; r2[2]=V.m[10]; }
    const float* R0=r0; const float* R1=r1v; const float* R2=r2;
    const float* perms[6][3] = { {R0,R1,R2},{R0,R2,R1},{R1,R0,R2},{R1,R2,R0},{R2,R0,R1},{R2,R1,R0} };
    const char* permNames[6] = { "r0,r1,r2","r0,r2,r1","r1,r0,r2","r1,r2,r0","r2,r0,r1","r2,r1,r0" };
    struct CamDef { const char* name; float p[3]; };
    float camA[3]={0,0,0}, camT[3]={0,0,0};
    if (vOk) { cam_from_view_row(V, camA); camT[0]=V.m[12]; camT[1]=V.m[13]; camT[2]=V.m[14]; }
    CamDef cams2[2] = { {"camA",{camA[0],camA[1],camA[2]}}, {"t",{camT[0],camT[1],camT[2]}} };
    int signs2[2] = {1,-1};
    const char* layouts[2] = {"row","col"};
    D4Comb all[48]; int allN=0;
    bool c_pass = false; float c_bestErr=99999.f; int c_bestN=0; const char* c_bestPerm="none"; const char* c_bestCam="none"; int c_bestSign=1; const char* c_bestLayout="none";

    if (hakemN > 0 && vOk && pOk && vpOk) {
        for(int pi=0; pi<6; pi++){
            for(int ci=0; ci<2; ci++){
                for(int si=0; si<2; si++){
                    for(int li=0; li<2; li++){
                        const float* e0=perms[pi][0]; const float* e1=perms[pi][1]; const float* e2=perms[pi][2];
                        float camx=cams2[ci].p[0], camy=cams2[ci].p[1], camz=cams2[ci].p[2];
                        int sg=signs2[si];
                        float sumErr=0; int n=0;
                        for(int ri=0; ri<refN; ri++){
                            if(!refs[ri].hasScr) continue;
                            float dx=refs[ri].tx-camx, dy=refs[ri].ty-camy, dz=refs[ri].tz-camz;
                            float vvx = dx*e0[0]+dy*e0[1]+dz*e0[2];
                            float vvy = dx*e1[0]+dy*e1[1]+dz*e1[2];
                            float vvz = (float)sg * (dx*e2[0]+dy*e2[1]+dz*e2[2]);
                            float vc[4];
                            if(li==0) mul_row(P, vvx,vvy,vvz,1.f, vc);
                            else      mul_col(P, vvx,vvy,vvz,1.f, vc);
                            if(!(vc[3]>0.0001f) || !is_finite_f(vc[3])) continue;
                            float ndcx=vc[0]/vc[3], ndcy=vc[1]/vc[3];
                            float sx=(ndcx*0.5f+0.5f)*(float)vp.Width + (float)vp.X;
                            float sy=(-ndcy*0.5f+0.5f)*(float)vp.Height + (float)vp.Y;
                            if(!is_finite_f(sx)||!is_finite_f(sy)) continue;
                            float ex=sx-refs[ri].sx, ey=sy-refs[ri].sy;
                            sumErr += sqrtf(ex*ex+ey*ey);
                            n++;
                        }
                        D4Comb cc{}; cc.permName=permNames[pi]; cc.camName=cams2[ci].name; cc.sign=sg; cc.layout=layouts[li];
                        cc.n=n; cc.avgErr=(n>0)?(sumErr/n):99999.f; cc.cam[0]=camx;cc.cam[1]=camy;cc.cam[2]=camz;
                        if(allN < 48) all[allN++]=cc;
                        /* log her combo (TAMAMI) */
                        Note("[D05d][build %s] C perm=%s cam=%s sign=%+d lay=%s n=%d avgErr=%.2fpx", B, cc.permName, cc.camName, cc.sign, cc.layout, cc.n, cc.avgErr);
                    }
                }
            }
        }
        /* en iyi 5 */
        for(int k=0;k<5 && k<allN;k++){
            int bi=k; for(int j=k+1;j<allN;j++){ if(all[j].n>=3 && (all[j].avgErr < all[bi].avgErr || all[bi].n<3)) bi=j; } 
            if(bi!=k){ D4Comb tmp=all[k]; all[k]=all[bi]; all[bi]=tmp; }
        }
        for(int k=0;k<5 && k<allN;k++){
            Note("[D05d][build %s] C_top%d perm=%s cam=%s sign=%+d lay=%s n=%d avgErr=%.2fpx", B, k+1, all[k].permName, all[k].camName, all[k].sign, all[k].layout, all[k].n, all[k].avgErr);
        }
        /* kabul */
        /* en iyi = n>=3 icinde min err */
        int bi=-1; for(int j=0;j<allN;j++){ if(all[j].n>=3){ if(bi<0||all[j].avgErr<all[bi].avgErr) bi=j; } }
        if(bi>=0){ c_bestErr=all[bi].avgErr; c_bestN=all[bi].n; c_bestPerm=all[bi].permName; c_bestCam=all[bi].camName; c_bestSign=all[bi].sign; c_bestLayout=all[bi].layout; }
        if(bi>=0 && all[bi].avgErr < 5.0f && all[bi].n >= 3) c_pass=true;
        Note("[D05d][build %s] C_en_iyi=%s hata=%.2f n=%d perm=%s kamera=%s isaret=%+d yerlesim=%s gate=%s", B, (bi>=0?c_bestPerm:"none"), c_bestErr, c_bestN, c_bestPerm, c_bestCam, c_bestSign, c_bestLayout, c_pass?"GECTI":"GECMEDI");
    } else {
        Note("[D05d][build %s] C atlandi hakemN=%d vOk=%d pOk=%d vpOk=%d", B, hakemN,(int)vOk,(int)pOk,(int)vpOk);
    }

    /* ===== D) Matris tarama (hakem yoksa veya C gecmezse) ===== */
    static int s_d4Phase = 0;
    static int s_d4Wait = 0;
    struct D4MatCand { uint32_t ofs; Mat4 m0; bool ok0; };
    static D4MatCand s_d4cands[32];
    static int s_d4candN = 0;

    bool doD = (!c_pass); /* hakem yoksa veya C gecmezse */
    int d_found = 0; uint32_t d_bestOfs = 0; float d_bestErr = 99999.f; int d_bestN = 0;

    if (doD) {
        if (s_d4Phase == 0) {
            /* ilk tarama: statik kriterlere uyanlari topla */
            s_d4candN = 0;
            for (uint32_t ofs = 0x240000; ofs + 64 <= 0x280000 && s_d4candN < 32; ofs += 4) {
                Mat4 M={}; bool ok = mat4_read((uint32_t)((uintptr_t)base + ofs), M);
                if (!ok) continue;
                bool fin = finiteMat(M);
                if (!fin) continue;
                bool m15z = (fabsf(M.m[15]) < 0.001f);
                bool persp = (fabsf(M.m[11]) > 0.5f || fabsf(M.m[14]) > 0.5f);
                if (!m15z || !persp) continue;
                /* ekstra: m[3],m[7] kucuk olmali (tipik proj/view) */
                s_d4cands[s_d4candN].ofs = ofs;
                s_d4cands[s_d4candN].m0 = M;
                s_d4cands[s_d4candN].ok0 = true;
                s_d4candN++;
            }
            Note("[D05d][build %s] D tarama1: aday=%d (0x240000..0x280000)", B, s_d4candN);
            s_d4Phase = 1;
            s_d4Wait = 0;
            return; /* 10 kare sonra tekrar gel */
        }
        if (s_d4Phase == 1) {
            s_d4Wait++;
            if (s_d4Wait < 10) return;
            /* ikinci okuma: degisenleri tut */
            struct D4Score { uint32_t ofs; float err; int n; };
            D4Score scores[32]; int scoreN=0;
            for(int i=0;i<s_d4candN && i<32;i++){
                Mat4 M1={}; bool ok1 = mat4_read((uint32_t)((uintptr_t)base + s_d4cands[i].ofs), M1);
                if(!ok1) continue;
                /* degisim kontrolu */
                float diff=0; for(int k=0;k<16;k++){ float d=M1.m[k]-s_d4cands[i].m0.m[k]; diff+=d*d; }
                diff = sqrtf(diff);
                bool changed = (diff > 0.001f);
                if (!changed) continue;
                d_found++;
                /* hakemle puanla (varsa) */
                float err=99999.f; int n=0;
                if (hakemN > 0 && vpOk) {
                    float sumErr=0; n=0;
                    for(int ri=0; ri<refN; ri++){
                        if(!refs[ri].hasScr) continue;
                        float vc[4]; mul_row(M1, refs[ri].tx, refs[ri].ty, refs[ri].tz, 1.f, vc);
                        if(!(vc[3]>0.0001f) || !is_finite_f(vc[3])) continue;
                        float sx=(vc[0]/vc[3]*0.5f+0.5f)*(float)vp.Width + (float)vp.X;
                        float sy=(-vc[1]/vc[3]*0.5f+0.5f)*(float)vp.Height + (float)vp.Y;
                        if(!is_finite_f(sx)||!is_finite_f(sy)) continue;
                        float ex=sx-refs[ri].sx, ey=sy-refs[ri].sy;
                        sumErr += sqrtf(ex*ex+ey*ey); n++;
                    }
                    err = (n>0)?(sumErr/n):99999.f;
                }
                Note("[D05d][build %s] D aday ofs=0x%X diff=%.4f err=%.2fpx n=%d", B, (unsigned)s_d4cands[i].ofs, diff, err, n);
                if (scoreN < 32) { scores[scoreN].ofs=s_d4cands[i].ofs; scores[scoreN].err=err; scores[scoreN].n=n; scoreN++; }
            }
            /* en iyi 3 */
            for(int k=0;k<3 && k<scoreN;k++){
                int bi=k; for(int j=k+1;j<scoreN;j++){ bool bjBetter=(scores[j].n>0 && (scores[j].err < scores[bi].err || scores[bi].n==0)); if(bjBetter) bi=j; }
                if(bi!=k){ D4Score t=scores[k]; scores[k]=scores[bi]; scores[bi]=t; }
            }
            for(int k=0;k<3 && k<scoreN;k++){
                Note("[D05d][build %s] D_top%d ofs=0x%X err=%.2fpx n=%d", B, k+1, (unsigned)scores[k].ofs, scores[k].err, scores[k].n);
            }
            if(scoreN>0 && scores[0].n>0){ d_bestOfs=scores[0].ofs; d_bestErr=scores[0].err; d_bestN=scores[0].n; }
            Note("[D05d][build %s] D_bulunan=%d en_iyi_ofs=0x%X hata=%.2f n=%d", B, d_found, (unsigned)d_bestOfs, d_bestErr, d_bestN);
            /* faz 2 tamam, asagiya dusup E+proof yaz */
        }
    } else {
        Note("[D05d][build %s] D atlandi (C gecti)", B);
    }

    /* ===== E) Bilgi toplama ===== */
    char verBuf[128] = "NOREAD";
    /* FileVersion via version.dll */
    {
        typedef DWORD (WINAPI *PFN_GetFileVersionInfoSizeA)(LPCSTR, LPDWORD);
        typedef BOOL  (WINAPI *PFN_GetFileVersionInfoA)(LPCSTR, DWORD, DWORD, LPVOID);
        typedef BOOL  (WINAPI *PFN_VerQueryValueA)(LPCVOID, LPCSTR, LPVOID*, PUINT);
        HMODULE hver = LoadLibraryA("version.dll");
        if (hver) {
            auto pSize = (PFN_GetFileVersionInfoSizeA)GetProcAddress(hver, "GetFileVersionInfoSizeA");
            auto pGet  = (PFN_GetFileVersionInfoA)GetProcAddress(hver, "GetFileVersionInfoA");
            auto pQuery= (PFN_VerQueryValueA)GetProcAddress(hver, "VerQueryValueA");
            char modPath[MAX_PATH]={0}; GetModuleFileNameA((HMODULE)base, modPath, MAX_PATH);
            if (pSize && pGet && pQuery && modPath[0]) {
                DWORD dummy=0; DWORD sz = pSize(modPath, &dummy);
                if (sz > 0 && sz < 65536) {
                    void* buf = malloc(sz);
                    if (buf) {
                        if (pGet(modPath, 0, sz, buf)) {
                            struct LANGANDCODEPAGE { WORD wLanguage; WORD wCodePage; } *lpTranslate=NULL; UINT cbTranslate=0;
                            if (pQuery(buf, "\\VarFileInfo\\Translation", (LPVOID*)&lpTranslate, &cbTranslate) && cbTranslate >= sizeof(LANGANDCODEPAGE)) {
                                char sub[128]; _snprintf_s(sub,sizeof(sub),_TRUNCATE,"\\StringFileInfo\\%04x%04x\\FileVersion", lpTranslate[0].wLanguage, lpTranslate[0].wCodePage);
                                char* val=NULL; UINT vlen=0;
                                if (pQuery(buf, sub, (LPVOID*)&val, &vlen) && val && vlen>0) {
                                    _snprintf_s(verBuf,sizeof(verBuf),_TRUNCATE,"%s", val);
                                }
                            }
                        }
                        free(buf);
                    }
                }
            }
            FreeLibrary(hver);
        }
    }
    /* SizeOfImage */
    uint32_t sizeOfImage = 0;
    __try {
        IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
        if (dos->e_magic == IMAGE_DOS_SIGNATURE) {
            IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
            if (nt->Signature == IMAGE_NT_SIGNATURE) sizeOfImage = nt->OptionalHeader.SizeOfImage;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { sizeOfImage = 0; }

    /* 4KB dump ENGINE_VARS @ base+0x251770 (0xAF4 bayt, 4096'ya tamamlanir) */
    bool dumpOk = false;
    {
        uint8_t dumpBuf[4096]; memset(dumpBuf,0,sizeof(dumpBuf));
        bool rOk = true;
        __try { memcpy(dumpBuf, (void*)(base + 0x251770), 4096); } __except(EXCEPTION_EXECUTE_HANDLER) { rOk=false; }
        if (rOk) {
            HANDLE hf = CreateFileA("C:\\zula\\d05d_dump_251770_4k.bin", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (hf != INVALID_HANDLE_VALUE) {
                DWORD wr=0; WriteFile(hf, dumpBuf, 4096, &wr, NULL); CloseHandle(hf); dumpOk = (wr==4096);
            }
        }
    }
    Note("[D05d][build %s] E_ver=%s size=0x%X dump=%s", B, verBuf, (unsigned)sizeOfImage, dumpOk?"ok":"NOREAD");

    /* ===== FINAL PROOF ===== */
    /* first hakem sample info */
    const char* hakemEntStr = "none"; char hakemEntBuf[32]; char hakemScrBuf[48]; const char* hakemRetStr="none";
    for(int i=0;i<refN;i++){ if(refs[i].hasScr){ _snprintf_s(hakemEntBuf,sizeof(hakemEntBuf),_TRUNCATE,"%p", refs[i].ent); hakemEntStr=hakemEntBuf; _snprintf_s(hakemScrBuf,sizeof(hakemScrBuf),_TRUNCATE,"(%.1f,%.1f)", refs[i].sx, refs[i].sy); hakemRetStr=refs[i].retVal>0.5f?"ptr":"null"; break; } }
    if (hakemN==0) { _snprintf_s(hakemScrBuf,sizeof(hakemScrBuf),_TRUNCATE,"NOREAD"); }

    bool gate = c_pass || (d_found>0 && d_bestN>=3 && d_bestErr < 5.0f);
    Note("[D05d] A_eslesme=%d ENT_POS=0x%X B_hakem=%d ornek=ent=%s ret=%s scr=%s C_en_iyi=%s hata=%.2f perm=%s kamera=%s isaret=%+d yerlesim=%s D_bulunan=%d en_iyi_ofs=0x%X hata=%.2f E_ver=%s size=0x%X dump=%s gate=%s",
         matchCount, (entPosFound>=0?(unsigned)entPosFound:0u),
         hakemN, hakemEntStr, hakemRetStr, hakemScrBuf,
         c_bestPerm, c_bestErr, c_bestPerm, c_bestCam, c_bestSign, c_bestLayout,
         d_found, (unsigned)d_bestOfs, d_bestErr,
         verBuf, (unsigned)sizeOfImage, dumpOk?"ok":"NOREAD",
         gate?"GECTI":"GECMEDI");

    g_d05ddone = true;
}


static void fazd05e(void)
{
    if (g_d05edone) return;
    if (!g_d05aLogged || !g_d05ArtisOk) return;
    if (!g_c2done) return;
    const char* B = g_d05Build[0] ? g_d05Build : "?";
    uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
    if (!base) {
        Note("[D05e][build %s] base=NOREAD gate=HAKEM_YOK", B);
        g_d05edone = true; return;
    }

    fazb_resolve();
    uint32_t viewAnchor = view_anchor(base);
    uint32_t matVptr = rd32(base + 0x252174);   /* ENGINE_VARS+0xA04 */
    uint32_t matPptr = rd32(base + 0x25217C);   /* ENGINE_VARS+0xA0C */
    Mat4 V={}, P={};
    bool vOk = mat4_read(matVptr, V);
    bool pOk = mat4_read(matPptr, P);

    D3DVIEWPORT9 vp={}; bool vpOk=false;
    if (g_dev9) { __try { vpOk = SUCCEEDED(g_dev9->GetViewport(&vp)); } __except(EXCEPTION_EXECUTE_HANDLER) { vpOk=false; } }
    float cxp=0.f, cyp=0.f;
    if (vpOk) { cxp=(float)vp.X+(float)vp.Width*0.5f; cyp=(float)vp.Y+(float)vp.Height*0.5f; }
    else Note("[D05e][build %s] viewport=NOREAD", B);

    if (!g_vec_to_screen || !viewAnchor) {
        Note("[D05e][build %s] B=NOREAD vec_to_screen=%p viewAnchor=0x%08X gate=HAKEM_YOK", B, (void*)g_vec_to_screen, (unsigned)viewAnchor);
        g_d05edone = true; return;
    }

    auto i3 = [&](const int32_t v[3], char* out, size_t n) {
        _snprintf_s(out, n, _TRUNCATE, "(%ld,%ld,%ld)", (long)v[0],(long)v[1],(long)v[2]);
    };
    auto d3 = [&](const int32_t v[3], char* out, size_t n) {
        _snprintf_s(out, n, _TRUNCATE, "(%.3f,%.3f,%.3f)", (double)v[0]/1024.0,(double)v[1]/1024.0,(double)v[2]/1024.0);
    };

    /* ===== A) referans adaylari: ENT_POS = 0x10 (D05d'de kesinlendi, tekrar taranmaz) ===== */
    struct RefE {
        void* ent; float wx,wy,wz; float dist;
        int32_t pos[3]; bool posOk;
        int32_t scr[3]; bool scrOk;
        int32_t revA[3], revB[3];
        float sx,sy,sz;
    };
    RefE refs[64]; int refN=0;
    float camRef[3]={0,0,0}; if (vOk) cam_from_view_row(V, camRef);
    for (int i=0;i<g_candN && i<64;i++) {
        RefE r{}; FazcCand& c=g_cands[i];
        r.ent=c.ent; r.wx=c.tx; r.wy=c.ty; r.wz=c.tz;
        float dx=c.tx-camRef[0], dy=c.ty-camRef[1], dz=c.tz-camRef[2];
        r.dist=sqrtf(dx*dx+dy*dy+dz*dz);
        r.posOk=true; r.scrOk=false; r.sx=r.sy=r.sz=0.f;
        r.scr[0]=r.scr[1]=r.scr[2]=0;
        r.revA[0]=r.revA[1]=r.revA[2]=0; r.revB[0]=r.revB[1]=r.revB[2]=0;
        __try { memcpy(r.pos, (void*)((uint8_t*)c.ent + 0x10), 12); }
        __except(EXCEPTION_EXECUTE_HANDLER) { r.posOk=false; }
        refs[refN++]=r;
    }
    Note("[D05e][build %s] A_ref=%d ENT_POS=0x10 camRef=(%.2f,%.2f,%.2f)", B, refN, camRef[0],camRef[1],camRef[2]);

    /* ===== B) hakem: vec_to_screen(vPos, vScreen), ham int32 bitleri ===== */
    int scrNonzero=0, depthPos=0; void* Bret=nullptr; int nearest=-1;
    for (int i=0;i<refN;i++)
        if (refs[i].posOk && (nearest<0 || refs[i].dist < refs[nearest].dist)) nearest=i;

    for (int i=0;i<refN;i++) {
        if (!refs[i].posOk) continue;
        int32_t out[3]={0,0,0}; Vec3* ret=nullptr; bool callOk=false;
        __try { ret = g_vec_to_screen((Vec3*)refs[i].pos, (Vec3*)out); callOk=true; }
        __except(EXCEPTION_EXECUTE_HANDLER) { callOk=false; }
        if (!callOk) { Note("[D05e][build %s] B CALL_CRASH i=%d ent=%p", B, i, refs[i].ent); continue; }
        int32_t z3[3]={0,0,0};
        bool nz = (memcmp(out,z3,12)!=0);
        float dep = (float)out[2]/1024.f;
        if (nz) scrNonzero++;
        if (dep > 0.f) depthPos++;
        memcpy(refs[i].scr,out,12);
        refs[i].scrOk=nz;
        refs[i].sx=(float)out[0]/1024.f; refs[i].sy=(float)out[1]/1024.f; refs[i].sz=dep;
        if (i==0) Bret=(void*)ret;
        char p[64], r[64], f[96];
        i3(refs[i].pos,p,sizeof(p)); i3(out,r,sizeof(r)); d3(out,f,sizeof(f));
        Note("[D05e][build %s] B%d vpos=%s ret=%p vscr_raw=%s vscr=%s nz=%d dep=%.3f", B, i, p, (void*)ret, r, f, (int)nz, (double)dep);
    }

    /* B yedek: argumanlari ters dene */
    void* Tret=nullptr; int revNonzero=0; int revDepthPos=0;
    if (scrNonzero == 0) {
        for (int i=0;i<refN;i++) {
            if (!refs[i].posOk) continue;
            int32_t a[3]={0,0,0}, b[3]; memcpy(b, refs[i].pos, 12);
            Vec3* ret=nullptr; bool callOk=false;
            __try { ret = g_vec_to_screen((Vec3*)a, (Vec3*)b); callOk=true; }
            __except(EXCEPTION_EXECUTE_HANDLER) { callOk=false; }
            if (!callOk) { Note("[D05e][build %s] TERS CALL_CRASH i=%d", B, i); continue; }
            int32_t z3[3]={0,0,0};
            bool nz = (memcmp(a,z3,12)!=0) || (memcmp(b,refs[i].pos,12)!=0);
            if (nz) revNonzero++;
            int32_t src[3]; memcpy(src, (memcmp(a,z3,12)!=0)?a:b, 12);
            if ((float)src[2]/1024.f > 0.f) revDepthPos++;
            memcpy(refs[i].revA,a,12); memcpy(refs[i].revB,b,12);
            if (i==0) Tret=(void*)ret;
            char c1[64],c2[64],c3[96],c4[96];
            i3(a,c1,sizeof(c1)); i3(b,c2,sizeof(c2)); d3(a,c3,sizeof(c3)); d3(b,c4,sizeof(c4));
            Note("[D05e][build %s] TERS%d ret=%p A_raw=%s A=%s B_raw=%s B=%s nz=%d", B, i, (void*)ret, c1, c3, c2, c4, (int)nz);
        }
        if (revNonzero > 0) {
            for (int i=0;i<refN;i++) {
                if (!refs[i].posOk) continue;
                int32_t z3[3]={0,0,0}; int32_t chosen[3];
                memcpy(chosen, (memcmp(refs[i].revA,z3,12)!=0)?refs[i].revA:refs[i].revB, 12);
                memcpy(refs[i].scr,chosen,12);
                refs[i].scrOk=(memcmp(chosen,z3,12)!=0);
                refs[i].sx=(float)chosen[0]/1024.f; refs[i].sy=(float)chosen[1]/1024.f; refs[i].sz=(float)chosen[2]/1024.f;
            }
            scrNonzero=revNonzero; depthPos=revDepthPos;
        }
    } else {
        Note("[D05e][build %s] TERS atlandi (scrNonzero=%d)", B, scrNonzero);
    }

    float nearUzak=-1.f; bool nearSane=false;
    if (nearest>=0) {
        nearUzak = sqrtf((refs[nearest].sx-cxp)*(refs[nearest].sx-cxp) + (refs[nearest].sy-cyp)*(refs[nearest].sy-cyp));
        nearSane = (refs[nearest].scrOk && nearUzak > 5.f && refs[nearest].sz > 0.f);
        Note("[D05e][build %s] SAGLAMA nearest=%d dist=%.2f scr=(%.2f,%.2f) merkezUzak=%.2f dep=%.3f sane=%d", B, nearest, refs[nearest].dist, refs[nearest].sx, refs[nearest].sy, nearUzak, refs[nearest].sz, (int)nearSane);
    }
    bool hakemYok = (refN>0 && scrNonzero==0);
    Note("[D05e][build %s] B_hakem=%d scrNonzero=%d depthPos=%d tersNonzero=%d Bret=%p Tret=%p", B, scrNonzero, scrNonzero, depthPos, revNonzero, Bret, Tret);

    /* ===== C) 48 kombinasyon ===== */
    struct ComboE { const char* perm; const char* cam; int sign; const char* lay; float err; int n; int on; };
    ComboE combos[48]; int combN=0;
    float cBestErr=99999.f; int cBestN=0; const char* cPerm="none", *cCam="none", *cLay="none"; int cSign=1; bool cPass=false;

    auto scoreCombo = [&](const float* e0,const float* e1,const float* e2,int sg,const float* cam,int lay,float* errOut,int* nOut,int* onOut) {
        float sum=0; int n=0,on=0;
        for (int i=0;i<refN;i++) {
            if (!refs[i].scrOk) continue;
            float dx=refs[i].wx-cam[0], dy=refs[i].wy-cam[1], dz=refs[i].wz-cam[2];
            float vx=dx*e0[0]+dy*e0[1]+dz*e0[2];
            float vy=dx*e1[0]+dy*e1[1]+dz*e1[2];
            float vz=(float)sg*(dx*e2[0]+dy*e2[1]+dz*e2[2]);
            if (!(vz>0.0001f) || !is_finite_f(vz)) continue;
            float vc[4];
            if (lay==0) mul_row(P,vx,vy,vz,1.f,vc); else mul_col(P,vx,vy,vz,1.f,vc);
            if (!(vc[3]>0.0001f) || !is_finite_f(vc[3])) continue;
            float sx=(vc[0]/vc[3]*0.5f+0.5f)*(float)vp.Width+(float)vp.X;
            float sy=(-vc[1]/vc[3]*0.5f+0.5f)*(float)vp.Height+(float)vp.Y;
            if (!is_finite_f(sx)||!is_finite_f(sy)) continue;
            float ex=sx-refs[i].sx, ey=sy-refs[i].sy;
            sum+=sqrtf(ex*ex+ey*ey); n++;
            if (vpOk && sx>=(float)vp.X && sx<=(float)vp.X+(float)vp.Width && sy>=(float)vp.Y && sy<=(float)vp.Y+(float)vp.Height) on++;
        }
        *errOut=(n>0)?(sum/n):99999.f; *nOut=n; *onOut=on;
    };

    if (!hakemYok && vOk && pOk && vpOk) {
        float rv0[3]={V.m[0],V.m[1],V.m[2]}, rv1[3]={V.m[4],V.m[5],V.m[6]}, rv2[3]={V.m[8],V.m[9],V.m[10]};
        const float* perms[6][3]={{rv0,rv1,rv2},{rv0,rv2,rv1},{rv1,rv0,rv2},{rv1,rv2,rv0},{rv2,rv0,rv1},{rv2,rv1,rv0}};
        const char* pn[6]={"r0,r1,r2","r0,r2,r1","r1,r0,r2","r1,r2,r0","r2,r0,r1","r2,r1,r0"};
        float ca[3]; cam_from_view_row(V,ca);
        float ct[3]={V.m[12],V.m[13],V.m[14]};
        float cams[2][3]={{ca[0],ca[1],ca[2]},{ct[0],ct[1],ct[2]}};
        const char* cn[2]={"camA","t"};
        int signs[2]={1,-1};
        for (int pi=0;pi<6;pi++) for (int ci=0;ci<2;ci++) for (int si=0;si<2;si++) for (int li=0;li<2;li++) {
            float err=0; int n=0,on=0;
            scoreCombo(perms[pi][0],perms[pi][1],perms[pi][2],signs[si],cams[ci],li,&err,&n,&on);
            ComboE cc{}; cc.perm=pn[pi]; cc.cam=cn[ci]; cc.sign=signs[si]; cc.lay=(li==0?"row":"col"); cc.err=err; cc.n=n; cc.on=on;
            if (combN<48) combos[combN++]=cc;
            Note("[D05e][build %s] C perm=%s cam=%s sign=%+d lay=%s n=%d on=%d err=%.2fpx", B, cc.perm,cc.cam,cc.sign,cc.lay,n,on,(double)err);
        }
        for (int k=0;k<5 && k<combN;k++) {
            int bi=k; for (int j=k+1;j<combN;j++) if (combos[j].n>=3 && (combos[j].err<combos[bi].err || combos[bi].n<3)) bi=j;
            if (bi!=k) { ComboE t=combos[k]; combos[k]=combos[bi]; combos[bi]=t; }
        }
        for (int k=0;k<5 && k<combN;k++)
            Note("[D05e][build %s] C_top%d perm=%s cam=%s sign=%+d lay=%s n=%d on=%d err=%.2fpx", B, k+1, combos[k].perm,combos[k].cam,combos[k].sign,combos[k].lay,combos[k].n,combos[k].on,(double)combos[k].err);
        for (int j=0;j<combN;j++) if (combos[j].n>=3 && combos[j].err<cBestErr) {
            cBestErr=combos[j].err; cBestN=combos[j].n; cPerm=combos[j].perm; cCam=combos[j].cam; cLay=combos[j].lay; cSign=combos[j].sign;
        }
        cPass=(cBestErr<5.f && cBestN>=3);
        Note("[D05e][build %s] C_en_iyi=%s hata=%.2f n=%d perm=%s kamera=%s isaret=%+d yerlesim=%s gate=%s", B, cPerm,(double)cBestErr,cBestN,cPerm,cCam,cSign,cLay, cPass?"GECTI":"GECMEDI");
    } else {
        Note("[D05e][build %s] C atlandi hakemYok=%d vOk=%d pOk=%d vpOk=%d", B, (int)hakemYok,(int)vOk,(int)pOk,(int)vpOk);
    }
    /* ===== D) matris tarama: desen kapigi YOK ===== */
    auto scoreMat = [&](const Mat4& M, int lay, float* errOut, int* nOut, int* onOut) {
        float sum=0; int n=0,on=0;
        for (int i=0;i<refN;i++) {
            if (!refs[i].scrOk) continue;
            float vc[4];
            if (lay==0) mul_row(M, refs[i].wx,refs[i].wy,refs[i].wz,1.f,vc);
            else        mul_col(M, refs[i].wx,refs[i].wy,refs[i].wz,1.f,vc);
            if (!(vc[3]>0.0001f)||!is_finite_f(vc[3])) continue;
            float sx=(vc[0]/vc[3]*0.5f+0.5f)*(float)vp.Width+(float)vp.X;
            float sy=(-vc[1]/vc[3]*0.5f+0.5f)*(float)vp.Height+(float)vp.Y;
            if (!is_finite_f(sx)||!is_finite_f(sy)) continue;
            float ex=sx-refs[i].sx, ey=sy-refs[i].sy;
            sum+=sqrtf(ex*ex+ey*ey); n++;
            if (vpOk && sx>=(float)vp.X && sx<=(float)vp.X+(float)vp.Width && sy>=(float)vp.Y && sy<=(float)vp.Y+(float)vp.Height) on++;
        }
        *errOut=(n>0)?(sum/n):99999.f; *nOut=n; *onOut=on;
    };

    struct DTop { uint32_t ofs; float err; int n; int lay; };
    DTop top[10]; for (int i=0;i<10;i++){ top[i].ofs=0; top[i].err=99999.f; top[i].n=0; top[i].lay=0; }
    uint32_t scanStart=0x240000, scanEnd=0x280000;
    size_t scanLen=(size_t)(scanEnd-scanStart);
    uint8_t* scanBuf=(uint8_t*)malloc(scanLen);
    bool bulk = (scanBuf!=NULL) && sread(base+scanStart, scanBuf, scanLen);
    if (!bulk) Note("[D05e][build %s] D bulk=NOREAD -> per-offset", B);
    int dCandN=0, dScored=0;
    for (uint32_t ofs=scanStart; ofs+64<=scanEnd; ofs+=4) {
        Mat4 M{};
        if (bulk) memcpy(M.m, scanBuf+(ofs-scanStart), 64);
        else if (!sread(base+ofs, M.m, 64)) continue;
        bool fin=true; int nz=0;
        for (int k=0;k<16;k++) { if (!is_finite_f(M.m[k])) { fin=false; break; } if (M.m[k]!=0.f) nz++; }
        if (!fin || nz<8) continue;
        dCandN++;
        float bestE=99999.f; int bestN=0, bestOn=0, bestLay=0;
        for (int lay=0;lay<2;lay++) {
            float e=0; int n=0,on=0; scoreMat(M,lay,&e,&n,&on);
            if (n>0 && e<bestE) { bestE=e; bestN=n; bestOn=on; bestLay=lay; }
        }
        dScored++;
        DTop c{}; c.ofs=ofs; c.err=bestE; c.n=bestN; c.lay=bestLay;
        for (int k=0;k<10;k++) {
            bool better = (c.n>0) && (top[k].n<=0 || c.err<top[k].err);
            if (better) { for (int m=9;m>k;m--) top[m]=top[m-1]; top[k]=c; break; }
        }
    }
    if (scanBuf) free(scanBuf);
    for (int k=0;k<10;k++)
        Note("[D05e][build %s] D_top%d ofs=0x%X err=%.2fpx n=%d lay=%s", B, k+1, (unsigned)top[k].ofs, (double)top[k].err, top[k].n, top[k].lay==0?"row":"col");
    float dBestErr=99999.f; uint32_t dBestOfs=0; int dBestN=0;
    if (top[0].n>0) { dBestErr=top[0].err; dBestOfs=top[0].ofs; dBestN=top[0].n; }
    bool dPass=(dBestErr<5.f && dBestN>0);
    Note("[D05e][build %s] D_bulunan=%d D_en_iyi=0x%X hata=%.2f n=%d gate=%s", B, dCandN, (unsigned)dBestOfs, (double)dBestErr, dBestN, dPass?"GECTI":"GECMEDI");

    /* D4 kontrol: mevcut V / P / V*P ayni puanlamaya sokulur */
    float vErr=99999.f, pErr=99999.f, vpErr=99999.f; int vN=0,pN=0,vpN=0;
    if (vOk) { int on=0; scoreMat(V,0,&vErr,&vN,&on); Note("[D05e][build %s] V_ref ptr=0x%08X hata=%.2f n=%d on=%d", B,(unsigned)matVptr,(double)vErr,vN,on); }
    if (pOk) { int on=0; scoreMat(P,0,&pErr,&pN,&on); Note("[D05e][build %s] P_ref ptr=0x%08X hata=%.2f n=%d on=%d", B,(unsigned)matPptr,(double)pErr,pN,on); }
    if (vOk && pOk) {
        Mat4 VP{}; for (int r=0;r<4;r++) for (int c=0;c<4;c++) { float s=0; for (int k=0;k<4;k++) s+=V.m[r*4+k]*P.m[k*4+c]; VP.m[r*4+c]=s; }
        int on=0; scoreMat(VP,0,&vpErr,&vpN,&on); Note("[D05e][build %s] VP_ref hata=%.2f n=%d on=%d", B,(double)vpErr,vpN,on);
    }

    /* ===== E) VirtualQuery bolge tipleri ===== */
    auto regType = [&](uint32_t ptr)->const char* {
        MEMORY_BASIC_INFORMATION mbi; memset(&mbi,0,sizeof(mbi));
        if (!ptr || !VirtualQuery((const void*)(uintptr_t)ptr,&mbi,sizeof(mbi))) return "NOREAD";
        switch (mbi.Type) {
            case MEM_IMAGE:   return "MEM_IMAGE";
            case MEM_PRIVATE: return "MEM_PRIVATE";
            case MEM_MAPPED:  return "MEM_MAPPED";
            default:          return "OTHER";
        }
    };
    const char* vReg=regType(matVptr), *pReg=regType(matPptr);
    char bolgeBuf[96]; _snprintf_s(bolgeBuf,sizeof(bolgeBuf),_TRUNCATE,"%s/%s",vReg,pReg);
    Note("[D05e][build %s] E_bolge V=0x%08X:%s P=0x%08X:%s", B,(unsigned)matVptr,vReg,(unsigned)matPptr,pReg);

    /* ===== KANIT ===== */
    char pv[64], pr[64], pd[96], pt[64], ptval[96];
    i3(refs[0].pos,pv,sizeof(pv));
    i3(refs[0].scr,pr,sizeof(pr));
    d3(refs[0].scr,pd,sizeof(pd));
    int32_t tsel[3]; { int32_t z3[3]={0,0,0}; memcpy(tsel,(memcmp(refs[0].revA,z3,12)!=0)?refs[0].revA:refs[0].revB,12); }
    i3(tsel,pt,sizeof(pt)); d3(tsel,ptval,sizeof(ptval));
    const char* gate = hakemYok ? "HAKEM_YOK" : ((cPass||dPass) ? "GECTI" : "GECMEDI");
    Note("[D05e] B_ret=%p vpos=%s vscr_raw=%s vscr=%s ters_ret=%p ters_scr=%s C_en_iyi=%s hata=%.2f D_en_iyi=0x%X hata=%.2f V_hata=%.2f P_hata=%.2f E_bolge=%s gate=%s",
         Bret, pv, pr, pd, Tret, ptval, cPerm, (double)cBestErr, (unsigned)dBestOfs, (double)dBestErr, (double)vErr, (double)pErr, bolgeBuf, gate);

    g_d05edone = true;
}


static void fazd05f(void)
{
    if (g_d05fdone) return;
    if (!g_d05aLogged || !g_d05ArtisOk) return;
    if (!g_c2done) return;
    const char* B = g_d05Build[0] ? g_d05Build : "?";
    uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
    if (!base) { Note("[D05f] F1_FAIL base=NOREAD gate=GECMEDI"); g_d05fdone=true; return; }

    /* ENGINE_VARS = acknex_base + 0x251770; camera +0x918, player +0x9B4 */
    uint32_t camPtr = rd32(base + 0x252088);
    uint32_t plrPtr = rd32(base + 0x252124);
    uint32_t viewAnchor = view_anchor(base);
    uint32_t matVptr = rd32(base + 0x252174);

    auto readPos10 = [&](uint32_t ptr, int32_t out[3])->bool {
        out[0]=out[1]=out[2]=0;
        if (!ptr) return false;
        bool ok=true;
        __try { memcpy(out, (void*)((uint8_t*)(uintptr_t)ptr + 0x10), 12); }
        __except(EXCEPTION_EXECUTE_HANDLER) { ok=false; }
        return ok;
    };
    auto isSentI = [&](int32_t v)->bool { return v == (int32_t)0x80000000; };
    auto isSentF = [&](float v)->bool { return (!is_finite_f(v)) || (v <= -2000000.0f); };
    auto f3 = [&](const float v[3], char* o, size_t n){ _snprintf_s(o,n,_TRUNCATE,"(%.2f,%.2f,%.2f)",(double)v[0],(double)v[1],(double)v[2]); };
    auto i3 = [&](const int32_t v[3], char* o, size_t n){ _snprintf_s(o,n,_TRUNCATE,"(%ld,%ld,%ld)",(long)v[0],(long)v[1],(long)v[2]); };

    int32_t camI[3]={0,0,0}, plrI[3]={0,0,0};
    bool camOk=readPos10(camPtr,camI), plrOk=readPos10(plrPtr,plrI);
    bool camSent = camOk && (isSentI(camI[0])||isSentI(camI[1])||isSentI(camI[2]));
    bool plrSent = plrOk && (isSentI(plrI[0])||isSentI(plrI[1])||isSentI(plrI[2]));
    float camP[3]={0,0,0}, plrP[3]={0,0,0};
    if (camOk) for(int k=0;k<3;k++) camP[k]=(float)camI[k]/1024.f;
    if (plrOk) for(int k=0;k<3;k++) plrP[k]=(float)plrI[k]/1024.f;

    float CAM[3]={0,0,0}; const char* secim="yok";
    if (camOk && !camSent) { memcpy(CAM,camP,12); secim="camera"; }
    else if (plrOk && !plrSent) { memcpy(CAM,plrP,12); secim="player"; }

    Mat4 V={}; bool vOk = mat4_read(matVptr,V);
    float tvec[3]={0,0,0}, camA[3]={0,0,0};
    if (vOk) { tvec[0]=V.m[12]; tvec[1]=V.m[13]; tvec[2]=V.m[14]; cam_from_view_row(V,camA); }
    float kontrolDist=3.402823466e+38f; const char* kontrol="yok";
    if (secim[0]!='y') {
        auto dist3=[&](const float a[3],const float b[3])->float{ float dx=a[0]-b[0],dy=a[1]-b[1],dz=a[2]-b[2]; return sqrtf(dx*dx+dy*dy+dz*dz); };
        float dt=dist3(CAM,tvec), da=dist3(CAM,camA);
        kontrolDist = (dt<=da)?dt:da; kontrol = (dt<=da)?"t":"camA";
        Note("[D05f][build %s] KONTROL %s dist=%.2f (t_dist=%.2f camA_dist=%.2f)", B, kontrol, kontrolDist, dt, da);
    }
    char sCam[64],sPlr[64],sT[64],sA[64],sC[64];
    i3(camI,sCam,sizeof(sCam)); i3(plrI,sPlr,sizeof(sPlr)); f3(tvec,sT,sizeof(sT)); f3(camA,sA,sizeof(sA)); f3(CAM,sC,sizeof(sC));
    Note("[D05f] F1 cam_ptr=0x%08X cam_pos=%s plr_pos=%s t=%s camA=%s secim=%s", (unsigned)camPtr, sCam, sPlr, sT, sA, secim);
    if (secim[0]=='y') {
        Note("[D05f] F1_FAIL camOk=%d camSent=%d plrOk=%d plrSent=%d gate=GECMEDI",(int)camOk,(int)camSent,(int)plrOk,(int)plrSent);
        g_d05fdone=true; return;
    }

    /* ===== F2 ===== */
    int32_t panI=0,tiltI=0; bool ptOk=false;
    if (viewAnchor) { __try { memcpy(&panI,(void*)((uint8_t*)(uintptr_t)viewAnchor+0x34),4); memcpy(&tiltI,(void*)((uint8_t*)(uintptr_t)viewAnchor+0x38),4); ptOk=true; } __except(EXCEPTION_EXECUTE_HANDLER){ ptOk=false; } }
    float ortYon[3]={0,0,0}; int yonN=0;
    for (int i=0;i<g_candN && i<64;i++) {
        FazcCand& c=g_cands[i];
        if (isSentF(c.tx)||isSentF(c.ty)||isSentF(c.tz)) continue;
        float dx=c.tx-CAM[0], dy=c.ty-CAM[1], dz=c.tz-CAM[2];
        float L=sqrtf(dx*dx+dy*dy+dz*dz); if (!(L>0.01f)||!is_finite_f(L)) continue;
        ortYon[0]+=dx/L; ortYon[1]+=dy/L; ortYon[2]+=dz/L; yonN++;
    }
    if (yonN>0) for(int k=0;k<3;k++) ortYon[k]/=(float)yonN;
    float oL=sqrtf(ortYon[0]*ortYon[0]+ortYon[1]*ortYon[1]+ortYon[2]*ortYon[2]);
    bool ortOk = (oL>0.001f)&&is_finite_f(oL);
    if (ortOk) for(int k=0;k<3;k++) ortYon[k]/=oL;
    else { ortYon[0]=0;ortYon[1]=1;ortYon[2]=0; }

    const float D2R=0.0174532925f;
    auto fwdFrom=[&](float p,float q,float out[3]){ float cp=cosf(p),sp=sinf(p),cq=cosf(q),sq=sinf(q); out[0]=cp*cq; out[1]=sp*cq; out[2]=sq; };
    auto angDeg=[&](const float a[3],const float b[3])->float{
        float d=a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
        if(d>1.f)d=1.f; if(d<-1.f)d=-1.f; return acosf(d)*57.2957795f;
    };
    float radAng=3.402823466e+38f, degAng=3.402823466e+38f; int radSign=1, degSign=1;
    float fRad[3],fDeg[3];
    if (ptOk) {
        float pr=(float)panI/1024.f, tr=(float)tiltI/1024.f;
        float pd=pr*D2R, td=tr*D2R;
        for(int sg=0;sg<2;sg++){
            int s=(sg==0)?1:-1;
            fwdFrom(pr, tr*(float)s, fRad); float a=angDeg(fRad,ortYon);
            if(a<radAng){ radAng=a; radSign=s; }
            fwdFrom(pd, td*(float)s, fDeg); float b=angDeg(fDeg,ortYon);
            if(b<degAng){ degAng=b; degSign=s; }
        }
    }
    const char* birim = (degAng<=radAng)?"deg":"rad";
    int selSign = (degAng<=radAng)?degSign:radSign;
    char sOrt[64]; f3(ortYon,sOrt,sizeof(sOrt));
    Note("[D05f] F2 ort_yon=%s n=%d panTilt=(%ld,%ld) rad_ang=%.2f deg_ang=%.2f isaret=%+d secilen=%s", sOrt, yonN, (long)panI,(long)tiltI, radAng, degAng, selSign, birim);

    /* ===== F3 ===== */
    float panSel=(float)panI/1024.f, tiltSel=(float)tiltI/1024.f;
    if (birim[0]=='d') { panSel*=D2R; tiltSel*=D2R; }
    tiltSel *= (float)selSign;
    float FWD[3]; fwdFrom(panSel,tiltSel,FWD);
    float upRef[3]={0,0,1};
    float RIGHT[3] = { -FWD[1], FWD[0], 0.f }; /* cross((0,0,1), fwd) */
    float rL=sqrtf(RIGHT[0]*RIGHT[0]+RIGHT[1]*RIGHT[1]+RIGHT[2]*RIGHT[2]);
    if(rL>0.0001f) for(int k=0;k<3;k++) RIGHT[k]/=rL; else { RIGHT[0]=1;RIGHT[1]=0;RIGHT[2]=0; }
    float UP[3] = { FWD[1]*RIGHT[2]-FWD[2]*RIGHT[1], FWD[2]*RIGHT[0]-FWD[0]*RIGHT[2], FWD[0]*RIGHT[1]-FWD[1]*RIGHT[0] };
    float uL=sqrtf(UP[0]*UP[0]+UP[1]*UP[1]+UP[2]*UP[2]);
    if(uL>0.0001f) for(int k=0;k<3;k++) UP[k]/=uL;

    int32_t fovRaw=0; bool fovOk=false;
    if (viewAnchor) { __try { memcpy(&fovRaw,(void*)((uint8_t*)(uintptr_t)viewAnchor+0x48),4); fovOk=true; } __except(EXCEPTION_EXECUTE_HANDLER){ fovOk=false; } }
    float fovRad=1.57079632679f; const char* fovSrc="fallback90";
    if (fovOk && !isSentI(fovRaw)) {
        float fr=(float)fovRaw/1024.f;
        if (fr>0.05f && fr<3.0f) { fovRad=fr; fovSrc="view+0x48/1024"; }
    }
    D3DVIEWPORT9 vp={}; bool vpOk=false;
    if (g_dev9) { __try { vpOk=SUCCEEDED(g_dev9->GetViewport(&vp)); } __except(EXCEPTION_EXECUTE_HANDLER){ vpOk=false; } }
    float W=(float)vp.Width, H=(float)vp.Height;
    float aspect=(H>0.f)?(W/H):1.f;
    float f=1.f/tanf(fovRad*0.5f);
    char sFwd[64],sRight[64],sUp[64]; f3(FWD,sFwd,sizeof(sFwd)); f3(RIGHT,sRight,sizeof(sRight)); f3(UP,sUp,sizeof(sUp));
    Note("[D05f] F3 fov_raw=%ld fov_rad=%.6f kaynak=%s W=%.0f H=%.0f aspect=%.4f f=%.4f fwd=%s right=%s up=%s", (long)fovRaw, fovRad, fovSrc, W,H,aspect,f, sFwd,sRight,sUp);
    Note("[D05f] F3 fov_raw=%ld fov_rad=%.6f W=%.0f H=%.0f aspect=%.4f", (long)fovRaw, fovRad, W,H, aspect);

    auto proj = [&](const float p[3],float* sx,float* sy,float* vz)->bool{
        float dx=p[0]-CAM[0], dy=p[1]-CAM[1], dz=p[2]-CAM[2];
        float vx=dx*RIGHT[0]+dy*RIGHT[1]+dz*RIGHT[2];
        float vy=dx*UP[0]+dy*UP[1]+dz*UP[2];
        float vz2=dx*FWD[0]+dy*FWD[1]+dz*FWD[2];
        *vz=vz2;
        if (!(vz2>0.1f)||!is_finite_f(vz2)) return false;
        float ndcx=vx*f/aspect/vz2, ndcy=vy*f/vz2;
        *sx=(ndcx*0.5f+0.5f)*W+(float)vp.X;
        *sy=(-ndcy*0.5f+0.5f)*H+(float)vp.Y;
        return is_finite_f(*sx)&&is_finite_f(*sy);
    };
    float cxp=(float)vp.X+W*0.5f, cyp=(float)vp.Y+H*0.5f;
    float msx,msy,mvz, fsx,fsy,fvz, rsx,rsy,rvz, usx,usy,uvz;
    bool mOk=proj(CAM,&msx,&msy,&mvz);
    float tp[3]={CAM[0]+FWD[0]*500.f, CAM[1]+FWD[1]*500.f, CAM[2]+FWD[2]*500.f};
    bool fOk=proj(tp,&fsx,&fsy,&fvz);
    float rp[3]={tp[0]+RIGHT[0]*300.f,tp[1]+RIGHT[1]*300.f,tp[2]+RIGHT[2]*300.f};
    bool rOk=proj(rp,&rsx,&rsy,&rvz);
    float up[3]={tp[0]+UP[0]*300.f,tp[1]+UP[1]*300.f,tp[2]+UP[2]*300.f};
    bool uOk=proj(up,&usx,&usy,&uvz);
    float mdx=mOk?(msx-cxp):99999.f, mdy=mOk?(msy-cyp):99999.f;
    float fdx=fOk?(fsx-cxp):99999.f, fdy=fOk?(fsy-cyp):99999.f;
    bool rightOk=rOk&&fOk&&(rsx>fsx+1.f), upOk=uOk&&fOk&&(usy<fsy-1.f);
    Note("[D05f][build %s] F4 dokunur merkez=(%.2f,%.2f) fwd=(%.2f,%.2f) right=(%.2f,%.2f) up=(%.2f,%.2f)", B, msx,msy,fsx,fsy,rsx,rsy,usx,usy);

    /* ===== F4 adaylar ===== */
    int gecen=0; double sumRatio=0; float avgRatio=0; int sica=0;
    for (int i=0;i<g_candN && i<64;i++) {
        FazcCand& c=g_cands[i];
        if (isSentF(c.tx)||isSentF(c.ty)||isSentF(c.tz)) continue;
        float p[3]={c.tx,c.ty,c.tz}; float sx,sy,vz;
        if(!proj(p,&sx,&sy,&vz)) continue;
        if (vpOk && sx>=(float)vp.X && sx<=(float)vp.X+W && sy>=(float)vp.Y && sy<=(float)vp.Y+H) gecen++;
        if (!is_finite_f(sx)||!is_finite_f(sy)||fabsf(sx)>1000000.f||fabsf(sy)>1000000.f) sica++;
        float dx=c.tx-CAM[0],dy=c.ty-CAM[1],dz=c.tz-CAM[2];
        float dist=sqrtf(dx*dx+dy*dy+dz*dz);
        if(dist>0.01f&&is_finite_f(dist)) sumRatio+=dist/vz;
    }
    if (gecen>0) avgRatio=(float)(sumRatio/(double)gecen);
    bool gate = mOk&&fOk&&rightOk&&upOk && (fabsf(mdx)<5.f)&&(fabsf(mdy)<5.f)&&(fabsf(fdx)<5.f)&&(fabsf(fdy)<5.f)
             && (gecen>0) && (avgRatio>=0.80f&&avgRatio<=1.25f) && (sica==0);
    Note("[D05f] F4 merkez_dx=%.2f dy=%.2f fwd_dx=%.2f right_ok=%d up_ok=%d gecen=%d avg=%.4f sica=%d gate=%s", mdx,mdy,fdx,(int)rightOk,(int)upOk,gecen,avgRatio,sica,gate?"GECTI":"GECMEDI");

    /* ===== F5 (bilgi) ===== */
    void* f5ret=nullptr; int32_t f5scr[3]={0,0,0};
    __try { Vec3* r=g_vec_to_screen((Vec3*)camI,(Vec3*)f5scr); f5ret=(void*)r; } __except(EXCEPTION_EXECUTE_HANDLER){ f5ret=nullptr; }
    char s5[64]; i3(f5scr,s5,sizeof(s5));
    Note("[D05f] F5 ret=%p scr=%s (F5 karara katilmaz)", f5ret, s5);
    Note("[D05f] SONUC secim=%s kontrol=%s fov=%s gate=%s", secim, kontrol, fovSrc, gate?"GECTI":"GECMEDI");
    g_d05fdone=true;
}

static void fazd05g(void)
{
    if (g_d05gdone) return;
    if (!g_d05aLogged || !g_d05ArtisOk) return;
    if (!g_c2done) return;
    uint8_t* base=(uint8_t*)GetModuleHandleA("acknex.dll");
    if (!base) { Note("[D05g] G1_FAIL base=NOREAD gate=GECMEDI"); g_d05gdone=true; return; }

    uint32_t camPtr=rd32(base+0x252088), plrPtr=rd32(base+0x252124);
    uint32_t viewAnchor=view_anchor(base), matVptr=rd32(base+0x252174);
    Mat4 V={}; bool vOk=mat4_read(matVptr,V);

    auto hex64=[&](uint32_t ptr,char* out,size_t n)->bool{
        out[0]=0; if(!ptr) return false;
        bool ok=true; int pos=0;
        __try {
            uint8_t* p=(uint8_t*)(uintptr_t)ptr;
            for(int i=0;i<64;i++){
                if(i>0 && (i%4)==0 && pos+2<(int)n) out[pos++]=' ';
                if(pos+2>=(int)n) break;
                pos+=_snprintf_s(out+pos,n-pos,_TRUNCATE,"%02X",p[i]);
            }
            out[pos]=0;
        } __except(EXCEPTION_EXECUTE_HANDLER){ ok=false; out[0]=0; }
        return ok;
    };
    auto sentI=[&](int32_t v)->bool{ return v==(int32_t)0x80000000; };
    auto badF=[&](float v)->bool{ return (!is_finite_f(v))||(fabsf(v)<0.0001f)||(v<=-2000000.0f); };
    auto f3=[&](const float v[3],char* o,size_t n){ _snprintf_s(o,n,_TRUNCATE,"(%.2f,%.2f,%.2f)",(double)v[0],(double)v[1],(double)v[2]); };

    char hdCam[256]={0}, hdPlr[256]={0};
    bool hc=hex64(camPtr,hdCam,sizeof(hdCam)), hp=hex64(plrPtr,hdPlr,sizeof(hdPlr));
    Note("[D05g][build %s] G1 cam_ptr=0x%08X hd=%s", g_d05Build[0]?g_d05Build:"?", (unsigned)camPtr, hc?hdCam:"NOREAD");
    Note("[D05g][build %s] G1 plr_ptr=0x%08X hd=%s", g_d05Build[0]?g_d05Build:"?", (unsigned)plrPtr, hp?hdPlr:"NOREAD");

    int32_t ci[3]={0,0,0}; bool camEntOk=false;
    if (camPtr) { __try { memcpy(ci,(void*)((uint8_t*)(uintptr_t)camPtr+0x10),12); camEntOk=true; } __except(EXCEPTION_EXECUTE_HANDLER){ camEntOk=false; } }
    bool ciValid = camEntOk && (ci[0]!=0||ci[1]!=0||ci[2]!=0) && !sentI(ci[0])&&!sentI(ci[1])&&!sentI(ci[2]);
    Note("[D05g] G1 cam_ent=0x%08X +0x10=(%ld,%ld,%ld) gecerli=%d", (unsigned)camPtr,(long)ci[0],(long)ci[1],(long)ci[2],(int)ciValid);

    struct CamCand { const char* name; float p[3]; };
    CamCand cams[3]; int camN=0;
    if (ciValid) { CamCand c{"cam_ent",{(float)ci[0]/1024.f,(float)ci[1]/1024.f,(float)ci[2]/1024.f}}; cams[camN++]=c; }
    float tvec[3]={0,0,0}, camA[3]={0,0,0};
    if (vOk) {
        tvec[0]=V.m[12]; tvec[1]=V.m[13]; tvec[2]=V.m[14];
        float r0[3]={V.m[0],V.m[1],V.m[2]}, r1[3]={V.m[4],V.m[5],V.m[6]}, r2[3]={V.m[8],V.m[9],V.m[10]};
        for(int k=0;k<3;k++) camA[k]=-(tvec[0]*r0[k]+tvec[1]*r1[k]+tvec[2]*r2[k]);
    }
    if (vOk && !badF(tvec[0])&&!badF(tvec[1])&&!badF(tvec[2])) { CamCand c{"t",{tvec[0],tvec[1],tvec[2]}}; cams[camN++]=c; }
    if (vOk && !badF(camA[0])&&!badF(camA[1])&&!badF(camA[2])) { CamCand c{"camA",{camA[0],camA[1],camA[2]}}; cams[camN++]=c; }
    char ad[128]; ad[0]=0; int ap=0;
    for(int i=0;i<camN;i++) ap+=_snprintf_s(ad+ap,sizeof(ad)-ap,_TRUNCATE,"%s%s",i?"|":"",cams[i].name);
    Note("[D05g] G1 cam_ent=0x%08X hd=%s adaylar=%d isimler=%s", (unsigned)camPtr, hc?hdCam:"NOREAD", camN, ad);
    if (camN==0) { Note("[D05g] G1_FAIL camN=0 gate=GECMEDI"); g_d05gdone=true; return; }

    /* ===== G2 ===== */
    int32_t fovRaw=0,panI=0,tiltI=0; bool fovOk=false,ptOk=false;
    if (viewAnchor) {
        __try { memcpy(&fovRaw,(void*)((uint8_t*)(uintptr_t)viewAnchor+0x48),4); fovOk=true; } __except(EXCEPTION_EXECUTE_HANDLER){ fovOk=false; }
        __try { memcpy(&panI,(void*)((uint8_t*)(uintptr_t)viewAnchor+0x34),4); memcpy(&tiltI,(void*)((uint8_t*)(uintptr_t)viewAnchor+0x38),4); ptOk=true; } __except(EXCEPTION_EXECUTE_HANDLER){ ptOk=false; }
    }
    float fovRad=1.5708f; const char* fovSrc="fallback";
    if (fovOk && !sentI(fovRaw)) { float r=(float)fovRaw/65536.f; if(r>=0.2f&&r<=2.6f){fovRad=r;fovSrc="raw/65536";} }
    float pan=(ptOk&&!sentI(panI))?((float)panI/65536.f):0.f;
    float tilt=(ptOk&&!sentI(tiltI))?((float)tiltI/65536.f):0.f;
    float f=1.f/tanf(fovRad*0.5f);

    D3DVIEWPORT9 vp={}; bool vpOk=false;
    if (g_dev9) { __try { vpOk=SUCCEEDED(g_dev9->GetViewport(&vp)); } __except(EXCEPTION_EXECUTE_HANDLER){ vpOk=false; } }
    float W=(float)vp.Width,H=(float)vp.Height,aspect=(H>0.f)?(W/H):1.f;
    float cxp=(float)vp.X+W*0.5f, cyp=(float)vp.Y+H*0.5f;

    struct Comb { int ci,vi,ti; int gecen; float avg,dev; float cam[3]; float fwd[3],right[3],up[3]; };
    Comb all[24]; int allN=0;
    float cp=cosf(pan),sp=sinf(pan),cq=cosf(tilt),sq=sinf(tilt);
    float pairs[4][2]={{cp,sp},{sp,cp},{-cp,-sp},{-sp,-cp}};
    const char* vname[4]={"cos,sin","sin,cos","-cos,-sin","-sin,-cos"};

    auto buildBasis=[&](int vi,int ti,float fwd[3],float right[3],float up[3]){
        float s=(ti==0)?1.f:-1.f;
        float fx=pairs[vi][0]*cq, fy=pairs[vi][1]*cq, fz=s*sq;
        float L=sqrtf(fx*fx+fy*fy+fz*fz);
        if(L>0.0001f){fx/=L;fy/=L;fz/=L;} else {fx=0;fy=1;fz=0;}
        fwd[0]=fx;fwd[1]=fy;fwd[2]=fz;
        float rx=-fy, ry=fx, rz=0.f; /* cross((0,0,1), fwd) = (-fy, fx, 0) */
        float rL=sqrtf(rx*rx+ry*ry+rz*rz);
        if(rL>0.0001f){rx/=rL;ry/=rL;rz/=rL;}else{rx=1;ry=0;rz=0;}
        right[0]=rx;right[1]=ry;right[2]=rz;
        float ux=fy*rz-fz*ry, uy=fz*rx-fx*rz, uz=fx*ry-fy*rx;
        float uL=sqrtf(ux*ux+uy*uy+uz*uz);
        if(uL>0.0001f){ux/=uL;uy/=uL;uz/=uL;}else{ux=0;uy=0;uz=1;}
        up[0]=ux;up[1]=uy;up[2]=uz;
    };

    auto projCam=[&](const float cam[3],const float right[3],const float up[3],const float fwd[3],const float p[3],float* sx,float* sy,float* vz)->bool{
        *sx=0.f;*sy=0.f;*vz=0.f;
        float dx=p[0]-cam[0],dy=p[1]-cam[1],dz=p[2]-cam[2];
        float D=sqrtf(dx*dx+dy*dy+dz*dz);
        if(D<0.001f){ *sx=cxp;*sy=cyp;*vz=1.f; return true; }
        float vx=dx*right[0]+dy*right[1]+dz*right[2];
        float vy=dx*up[0]+dy*up[1]+dz*up[2];
        float z=dx*fwd[0]+dy*fwd[1]+dz*fwd[2];
        *vz=z;
        if(!(z>0.1f)||!is_finite_f(z)) return false;
        float nx=vx*f/aspect/z, ny=vy*f/z;
        *sx=(nx*0.5f+0.5f)*W+(float)vp.X;
        *sy=(-ny*0.5f+0.5f)*H+(float)vp.Y;
        return is_finite_f(*sx)&&is_finite_f(*sy);
    };

    for(int k=0;k<camN;k++) for(int vi=0;vi<4;vi++) for(int ti=0;ti<2;ti++){
        float F[3],R[3],U[3]; buildBasis(vi,ti,F,R,U);
        int gecen=0; double sumR=0,sumDev=0; int n=0;
        for(int i=0;i<g_candN&&i<64;i++){
            FazcCand& c=g_cands[i];
            if(badF(c.tx)||badF(c.ty)||badF(c.tz)) continue;
            float p[3]={c.tx,c.ty,c.tz},sx,sy,z;
            if(!projCam(cams[k].p,R,U,F,p,&sx,&sy,&z)) continue;
            if(vpOk&&sx>=(float)vp.X&&sx<=(float)vp.X+W&&sy>=(float)vp.Y&&sy<=(float)vp.Y+H) gecen++;
            float dx=p[0]-cams[k].p[0],dy=p[1]-cams[k].p[1],dz=p[2]-cams[k].p[2];
            float dist=sqrtf(dx*dx+dy*dy+dz*dz);
            if(dist>0.01f&&is_finite_f(dist)){ float rt=dist/z; sumR+=rt; sumDev+=fabsf(1.f-rt); n++; }
        }
        Comb c{}; c.ci=k;c.vi=vi;c.ti=ti;c.gecen=gecen;
        c.avg=(n>0)?(float)(sumR/(double)n):0.f; c.dev=(n>0)?(float)(sumDev/(double)n):3.402823466e+38f;
        memcpy(c.cam,cams[k].p,12); memcpy(c.fwd,F,12); memcpy(c.right,R,12); memcpy(c.up,U,12);
        if(allN<24) all[allN++]=c;
        char camS[64],fwS[64]; f3(cams[k].p,camS,sizeof(camS)); f3(F,fwS,sizeof(fwS));
        Note("[D05g] G2 cam=%s var=%s tilt=%+d fov=%.6f gecen=%d avg=%.4f dev=%.4f fwd=%s", camS,vname[vi],(ti==0)?1:-1,fovRad,gecen,c.avg,c.dev,fwS);
    }
    for(int i=0;i<allN;i++) for(int j=i+1;j<allN;j++)
        if(all[j].gecen>all[i].gecen || (all[j].gecen==all[i].gecen && all[j].dev<all[i].dev)){ Comb t=all[i];all[i]=all[j];all[j]=t; }
    for(int k=0;k<5&&k<allN;k++){
        char camS[64],fwS[64]; f3(all[k].cam,camS,sizeof(camS)); f3(all[k].fwd,fwS,sizeof(fwS));
        Note("[D05g] G2 top%d cam=%s var=%s tilt=%+d gecen=%d avg=%.4f dev=%.4f fwd=%s", k+1,camS,vname[all[k].vi],((all[k].ti==0)?1:-1),all[k].gecen,all[k].avg,all[k].dev,fwS);
    }
    Comb& best=all[0];
    char bestCam[64]; f3(best.cam,bestCam,sizeof(bestCam));
    Note("[D05g] G2 fov_rad=%.6f kaynak=%s kombinasyon=%d en_iyi=cam=%s var=%s tilt=%+d gecen=%d avg=%.4f", fovRad,fovSrc,allN,bestCam,vname[best.vi],(best.ti==0)?1:-1,best.gecen,best.avg);
    Note("[D05g] G2 fov_rad=%.6f kombinasyon=%d en_iyi=cam=%s var=%d gecen=%d avg=%.4f", fovRad,allN,bestCam,best.vi,best.gecen,best.avg);
    /* ===== G3 ===== */
    float cam[3]; memcpy(cam,best.cam,12);
    float msx,msy,mz, fsx,fsy,fz, rsx,rsy,rz, usx,usy,uz;
    bool mOk=projCam(cam,best.right,best.up,best.fwd,cam,&msx,&msy,&mz);
    float tp[3]={cam[0]+best.fwd[0]*500.f,cam[1]+best.fwd[1]*500.f,cam[2]+best.fwd[2]*500.f};
    bool fOk=projCam(cam,best.right,best.up,best.fwd,tp,&fsx,&fsy,&fz);
    /* right/up, fwd*500 derinliginde olculur: right/up ekseni fwd'ye dik
       oldugundan cam+right*300 / cam+up*300 icin v_view.z=0 (arka sayilir). */
    float rp[3]={tp[0]+best.right[0]*300.f,tp[1]+best.right[1]*300.f,tp[2]+best.right[2]*300.f};
    bool rOk=projCam(cam,best.right,best.up,best.fwd,rp,&rsx,&rsy,&rz);
    float up[3]={tp[0]+best.up[0]*300.f,tp[1]+best.up[1]*300.f,tp[2]+best.up[2]*300.f};
    bool uOk=projCam(cam,best.right,best.up,best.fwd,up,&usx,&usy,&uz);
    float mdx=mOk?(msx-cxp):99999.f, mdy=mOk?(msy-cyp):99999.f;
    float fdx=fOk?(fsx-cxp):99999.f, fdy=fOk?(fsy-cyp):99999.f;
    bool rightOk=rOk&&fOk&&(rsx>fsx+1.f), upOk=uOk&&fOk&&(usy<fsy-1.f);

    struct Near { float d,p[3]; }; Near nr[5]; int nrN=0;
    for(int i=0;i<g_candN&&i<64;i++){
        FazcCand& c=g_cands[i];
        if(badF(c.tx)||badF(c.ty)||badF(c.tz)) continue;
        float dx=c.tx-cam[0],dy=c.ty-cam[1],dz=c.tz-cam[2];
        float d=sqrtf(dx*dx+dy*dy+dz*dz); if(!is_finite_f(d)) continue;
        Near v{d,{c.tx,c.ty,c.tz}};
        int at=-1; for(int k=0;k<nrN;k++) if(d<nr[k].d){at=k;break;}
        if(at>=0){ for(int k=4;k>at;k--) nr[k]=nr[k-1]; nr[at]=v; if(nrN<5) nrN++; }
        else if(nrN<5){ nr[nrN++]=v; }
    }
    char nearS[320]; nearS[0]=0; int np=0;
    for(int k=0;k<nrN;k++){
        char q[80]; f3(nr[k].p,q,sizeof(q));
        np+=_snprintf_s(nearS+np,sizeof(nearS)-np,_TRUNCATE,"%s%s(%.0f)",k?" ":"",q,nr[k].d);
    }
    bool gate = mOk&&fOk&&rightOk&&upOk && (fabsf(mdx)<5.f)&&(fabsf(mdy)<5.f)&&(fabsf(fdx)<5.f)&&(fabsf(fdy)<5.f) && (best.gecen>=3);
    Note("[D05g][build %s] G3 merkez=(%.2f,%.2f) fwd500=(%.2f,%.2f) right300=(%.2f,%.2f) up300=(%.2f,%.2f) mOk=%d fOk=%d (right/up taban=fwd500)", g_d05Build[0]?g_d05Build:"?",msx,msy,fsx,fsy,rsx,rsy,usx,usy,(int)mOk,(int)fOk);
    Note("[D05g] G3 merkez_dx=%.2f dy=%.2f fwd_dx=%.2f right_ok=%d up_ok=%d yakin5=%s gate=%s", mdx,mdy,fdx,(int)rightOk,(int)upOk,nearS,gate?"GECTI":"GECMEDI");
    g_d05gdone=true;
}


/* ================= D1+D2+D3: kutu geometrisi / cizim / suzge =================
   Projeksiyon DONMUS: D0.5g G3 karari degistirilmez.
   cam = view matrisinin t'si, forward = (cos p, sin p, -sin q),
   fov = raw/65536, right = norm(cross((0,0,1),forward)), up = cross(forward,right).
   Salt okuma: tum ent/vektor okumalari sread/rd32/rdflt veya __try/__except. */

static bool  g_d1done   = false;
static bool  g_d1yedek  = false;
static int   g_d1offs   = -1;
static int   g_d1tutan  = 0;
static int   g_d1duzen  = -1;          /* 0 = [minx,miny,minz,maxx,maxy,maxz], 1 = [minx,maxx,...] */
static int   g_d1mono   = 0;
static float g_d1hNear  = 0.f;
static float g_d1hFar   = 0.f;
static float g_d1unitH[64] = {};
static float g_d1lo[64][3] = {};
static float g_d1hi[64][3] = {};
static bool  g_d1bOk[64] = {};
static int   g_d1n = 0;
static int   g_d2drawn = 0;

struct D1Proj
{
    float cam[3], fwd[3], right[3], up[3];
    float f, W, H, aspect, vx, vy;
    D3DVIEWPORT9 vp;
};

static bool d1_read_pos(void* ent, float p[3])
{
    p[0]=p[1]=p[2]=0.f;
    if (!ent) return false;
    int32_t a[3] = {0,0,0};
    bool ok = true;
    __try { memcpy(a, (uint8_t*)ent + 0x10, 12); }
    __except(EXCEPTION_EXECUTE_HANDLER) { ok = false; }
    if (!ok) return false;
    if (a[0] == (int32_t)0x80000000 || a[1] == (int32_t)0x80000000 || a[2] == (int32_t)0x80000000) return false;
    if (a[0]==0 && a[1]==0 && a[2]==0) return false;
    p[0]=(float)a[0]/1024.f; p[1]=(float)a[1]/1024.f; p[2]=(float)a[2]/1024.f;
    for (int k=0;k<3;k++) if (!is_finite_f(p[k]) || fabsf(p[k])>100000.f) return false;
    return true;
}

/* ================= D1e: pan/tilt yon kurulumu + P0..P5 =================
   P matrisi hakemi: row3=[0,0,-4.0002,0], row2=[0,0,1,1] -> w = v_view.z.
   Ekrandaki aday icin w>0 ve mesafe/w ~= 1.0; yon seciminin tek hakemidir.
   Matris eksenleri aranmaz (P2 fallback disinda). cam=t, fov=raw/65536.
   Salt okuma: tum ent/vektor/matris okumalari __try/__except. */

static bool  g_eP0done  = false;
static bool  g_eLocked  = false;
static const char* g_eGate = "BEKLIYOR";
static char  g_eSecilen[32] = "?";
static int   g_eIsaret  = 0;
static float g_eF[3] = {0,1,0}, g_eR[3] = {1,0,0}, g_eU[3] = {0,0,1};
static int   g_eLogCycle = 0;

struct ERow { int turn; int sgn; int gecen; float avg; float sapma; float avgAll; int n; };

static const char* e_turnName(int t)
{
    static const char* nm[4] = {"0","+90","-90","180"};
    return (t>=0 && t<4) ? nm[t] : "?";
}

static void e_basis(float pan, float tilt, float f[3], float r[3], float u[3])
{
    float cp=cosf(pan), sp=sinf(pan), cq=cosf(tilt), sq=sinf(tilt);
    f[0]=cp*cq; f[1]=sp*cq; f[2]=sq;
    float L=sqrtf(f[0]*f[0]+f[1]*f[1]+f[2]*f[2]);
    if (L>0.0001f && is_finite_f(L)) { f[0]/=L; f[1]/=L; f[2]/=L; }
    /* up_ref=(0,0,1), right=norm(cross(up,fwd)), up=cross(fwd,right) */
    r[0]=-f[1]; r[1]=f[0]; r[2]=0.f;
    float rL=sqrtf(r[0]*r[0]+r[1]*r[1]);
    if (rL>0.0001f) { r[0]/=rL; r[1]/=rL; } else { r[0]=1.f; r[1]=0.f; }
    u[0]=f[1]*r[2]-f[2]*r[1];
    u[1]=f[2]*r[0]-f[0]*r[2];
    u[2]=f[0]*r[1]-f[1]*r[0];
    float uL=sqrtf(u[0]*u[0]+u[1]*u[1]+u[2]*u[2]);
    if (uL>0.0001f) { u[0]/=uL; u[1]/=uL; u[2]/=uL; }
}

static void d1_basis(const Mat4& V, int id, int sgn, float f[3], float r[3], float u[3])
{
    int ci = id/2;
    float vx = (ci==0)?V.m[0] : (ci==1)?V.m[4] : (ci==2)?V.m[8]  : (ci==3)?V.m[0] : (ci==4)?V.m[1] : V.m[2];
    float vy = (ci==0)?V.m[1] : (ci==1)?V.m[5] : (ci==2)?V.m[9]  : (ci==3)?V.m[4] : (ci==4)?V.m[5] : V.m[6];
    float vz = (ci==0)?V.m[2] : (ci==1)?V.m[6] : (ci==2)?V.m[10] : (ci==3)?V.m[8] : (ci==4)?V.m[9] : V.m[10];
    float fx=vx*sgn, fy=vy*sgn, fz=vz*sgn;
    float L=sqrtf(fx*fx+fy*fy+fz*fz);
    if (L>0.0001f) { fx/=L; fy/=L; fz/=L; } else { fx=0.f; fy=1.f; fz=0.f; }
    f[0]=fx; f[1]=fy; f[2]=fz;
    float rx=-fy, ry=fx, rz=0.f, rL=sqrtf(rx*rx+ry*ry+rz*rz);
    if (rL>0.0001f) { rx/=rL; ry/=rL; } else { rx=1.f; ry=0.f; }
    r[0]=rx; r[1]=ry; r[2]=0.f;
    float ux=fy*rz-fz*ry, uy=fz*rx-fx*rz, uz=fx*ry-fy*rx;
    float uL=sqrtf(ux*ux+uy*uy+uz*uz);
    if (uL>0.0001f) { ux/=uL; uy/=uL; uz/=uL; } else { ux=0.f; uy=0.f; uz=1.f; }
    u[0]=ux; u[1]=uy; u[2]=uz;
}

static ERow e_eval(const float cam[3], const float f[3], const float r[3], const float u[3],
                   const D1Proj& o, const float (*pts)[3], int pn, int turn, int sgn)
{
    ERow row{turn, sgn, 0, 9999.f, 9999.f, 9999.f, 0};
    double sumR=0, sumDev=0, sumEkran=0; int n=0, nEkran=0;
    for (int i=0;i<pn;i++) {
        float dx=pts[i][0]-cam[0], dy=pts[i][1]-cam[1], dz=pts[i][2]-cam[2];
        float zz=dx*f[0]+dy*f[1]+dz*f[2]; /* v_view.z = w */
        if (!(zz>0.1f) || !is_finite_f(zz)) continue;
        row.gecen++;
        float dist=sqrtf(dx*dx+dy*dy+dz*dz);
        if (!(dist>0.01f) || !is_finite_f(dist)) continue;
        double ratio=(double)dist/(double)zz; /* P hakemi: mesafe/w ~= 1.0 */
        sumR+=ratio; sumDev+=fabs(1.0-ratio); n++;
        float vx=dx*r[0]+dy*r[1]+dz*r[2];
        float vy=dx*u[0]+dy*u[1]+dz*u[2];
        float nx=vx*o.f/o.aspect/zz, ny=vy*o.f/zz;
        if (fabsf(nx)<=1.f && fabsf(ny)<=1.f) { sumEkran+=ratio; nEkran++; }
    }
    if (n>0) { row.avg=(float)(sumR/(double)n); row.sapma=(float)(sumDev/(double)n); }
    row.avgAll=(nEkran>0)?(float)(sumEkran/(double)nEkran):9999.f;
    row.n=nEkran;
    return row;
}

static void e_sort(ERow* rows, int n)
{
    for (int i=1;i<n;i++) {
        ERow key=rows[i]; int j=i-1;
        while (j>=0 && (rows[j].sapma > key.sapma ||
               (rows[j].sapma == key.sapma && rows[j].gecen < key.gecen))) {
            rows[j+1]=rows[j]; j--;
        }
        rows[j+1]=key;
    }
}

static bool d1e_setup(D1Proj& o)
{
    uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
    if (!base) return false;
    Mat4 V{};
    if (!mat4_read(rd32(base + 0x252174), V)) return false;

    float tvec[3] = { V.m[12], V.m[13], V.m[14] };
    memcpy(o.cam,tvec,12);

    uint32_t viewAnchor = view_anchor(base);
    int32_t panRaw=0, tiltRaw=0, fovRaw=0;
    bool pok=false, tok=false, fok=false;
    if (viewAnchor) {
        __try {
            uint8_t* va=(uint8_t*)(uintptr_t)viewAnchor;
            memcpy(&panRaw,va+0x34,4); pok=true;
            memcpy(&tiltRaw,va+0x38,4); tok=true;
            memcpy(&fovRaw,va+0x48,4); fok=true;
        } __except(EXCEPTION_EXECUTE_HANDLER) { pok=false; tok=false; fok=false; }
    }
    float pan=0.f, tilt=0.f, fov=1.5708f;
    if (pok && panRaw != (int32_t)0x80000000) pan=(float)panRaw/65536.f;
    if (tok && tiltRaw != (int32_t)0x80000000) tilt=(float)tiltRaw/65536.f;
    if (fok && fovRaw != (int32_t)0x80000000) { float r=(float)fovRaw/65536.f; if (r>=0.2f && r<=2.6f) fov=r; }
    o.f = 1.f/tanf(fov*0.5f);
    o.vp = D3DVIEWPORT9{}; o.vp.X=0; o.vp.Y=0; o.vp.Width=2560; o.vp.Height=1440;
    if (g_dev9) { __try { D3DVIEWPORT9 q{}; if (SUCCEEDED(g_dev9->GetViewport(&q))) o.vp=q; } __except(EXCEPTION_EXECUTE_HANDLER) {} }
    o.W=(float)o.vp.Width; o.H=(float)o.vp.Height;
    if (!(o.W>1.f)) o.W=2560.f; if (!(o.H>1.f)) o.H=1440.f;
    o.vx=(float)o.vp.X; o.vy=(float)o.vp.Y; o.aspect=(o.H>0.f)?(o.W/o.H):1.f;

    /* P0: pan/tilt'ten yon kurulumu */
    float p0f[3],p0r[3],p0u[3];
    e_basis(pan,tilt,p0f,p0r,p0u);
    if (!g_eP0done && (pok || tok)) {
        g_eP0done=true;
        Note("[P0] pan=%.6f tilt=%.6f fwd=(%.6f,%.6f,%.6f)", pan,tilt,p0f[0],p0f[1],p0f[2]);
    }

    if (g_eLocked) {
        memcpy(o.fwd,g_eF,12); memcpy(o.right,g_eR,12); memcpy(o.up,g_eU,12);
        return true;
    }

    float pts[64][3]; int pn=0;
    for (int i=0;i<g_candN && i<64;i++) { float p[3]; if (d1_read_pos(g_cands[i].ent,p)) { memcpy(pts[pn],p,12); pn++; } }
    if (pn < 3) return false;

    /* P1: p' = p + {0,+pi/2,-pi/2,pi} x tilt +/-  => 8 aday */
    static const float turns[4] = {0.f, 1.57079632679f, -1.57079632679f, 3.14159265359f};
    ERow rows[8]; float fA[8][3],rA[8][3],uA[8][3];
    int k=0;
    for (int t=0;t<4;t++) for (int s=0;s<2;s++) {
        int sgn=(s==0)?1:-1;
        e_basis(pan+turns[t], tilt*sgn, fA[k],rA[k],uA[k]);
        rows[k]=e_eval(o.cam,fA[k],rA[k],uA[k],o,pts,pn,t,sgn);
        k++;
    }
    e_sort(rows,8);

    /* P2: hakem avg 0.90..1.10 VE sapma<0.20 */
    static const char* mnames[6] = {"r0","r1","r2","c0","c1","c2"};
    ERow mrows[12]; float mF[12][3],mR[12][3],mU[12][3];
    const char* gate="MATRIS_YANLIS"; const char* secilen="?"; int isaret=0;
    float gAvg=rows[0].avg, gSap=rows[0].sapma; int gGecen=rows[0].gecen;
    bool p1ok = (rows[0].gecen>=3 && rows[0].avg>=0.90f && rows[0].avg<=1.10f && rows[0].sapma<0.20f);
    if (p1ok) {
        gate="KESIN";
        int idx=rows[0].turn*2 + (rows[0].sgn>0?0:1);
        memcpy(g_eF,fA[idx],12); memcpy(g_eR,rA[idx],12); memcpy(g_eU,uA[idx],12);
        char buf[32]; _snprintf_s(buf,sizeof(buf),_TRUNCATE,"p%s%+d",e_turnName(rows[0].turn),rows[0].sgn);
        secilen=buf; isaret=rows[0].sgn;
    } else {
        int mk=0;
        for (int ci=0;ci<6;ci++) for (int sg=0;sg<2;sg++) {
            int sgn=(sg==0)?1:-1;
            d1_basis(V,ci*2+sg,sgn,mF[mk],mR[mk],mU[mk]);
            mrows[mk]=e_eval(o.cam,mF[mk],mR[mk],mU[mk],o,pts,pn,ci,sgn);
            mk++;
        }
        e_sort(mrows,12);
        bool mok = (mrows[0].gecen>=3 && mrows[0].avg>=0.90f && mrows[0].avg<=1.10f && mrows[0].sapma<0.20f);
        if (mok) {
            gate="MATRIS_EKSEN";
            gAvg=mrows[0].avg; gSap=mrows[0].sapma; gGecen=mrows[0].gecen;
            int id=mrows[0].turn*2 + (mrows[0].sgn>0?0:1);
            memcpy(g_eF,mF[id],12); memcpy(g_eR,mR[id],12); memcpy(g_eU,mU[id],12);
            char buf[32]; _snprintf_s(buf,sizeof(buf),_TRUNCATE,"%s%+d",mnames[mrows[0].turn],mrows[0].sgn);
            secilen=buf; isaret=mrows[0].sgn;
        }
    }

    bool logNow = (g_eLogCycle==0) || ((g_eLogCycle%60)==0);
    if (logNow) {
        char tablo[640]; tablo[0]=0; int tp=0;
        for (int i=0;i<8;i++) {
            ERow& q=rows[i];
            tp+=_snprintf_s(tablo+tp,sizeof(tablo)-tp,_TRUNCATE,
                "%sp%s%+d:g%d/a%.3f/s%.3f", i?",":"",e_turnName(q.turn),q.sgn,q.gecen,q.avg,q.sapma);
            Note("[P1] aday#%d donus=%s isaret=%+d gecen=%d avg=%.4f sapma=%.4f avg_ekran=%.4f n_ekran=%d",
                 i+1,e_turnName(q.turn),q.sgn,q.gecen,q.avg,q.sapma,q.avgAll,q.n);
        }
        Note("[P1] tablo=(%s) en_iyi=donus=%s isaret=%+d gecen=%d avg=%.4f sapma=%.4f",
             tablo,e_turnName(rows[0].turn),rows[0].sgn,rows[0].gecen,rows[0].avg,rows[0].sapma);
    }
    g_eLogCycle++;
    g_eGate=gate;
    _snprintf_s(g_eSecilen,sizeof(g_eSecilen),_TRUNCATE,"%s",secilen);
    g_eIsaret=isaret;
    if (logNow || strcmp(gate,"KESIN")==0 || strcmp(gate,"MATRIS_EKSEN")==0) {
        Note("[P2] gate=%s secilen=%s isaret=%+d gecen=%d avg=%.4f sapma=%.4f",
             gate,secilen,isaret,gGecen,gAvg,gSap);
    }
    if (strcmp(gate,"MATRIS_YANLIS")==0) return false;
    g_eLocked=true;
    memcpy(o.fwd,g_eF,12); memcpy(o.right,g_eR,12); memcpy(o.up,g_eU,12);
    return true;
}

static bool d1_project(const D1Proj& o, const float p[3], float* sx, float* sy, float* z)
{
    *sx=0.f; *sy=0.f; *z=0.f;
    float dx=p[0]-o.cam[0], dy=p[1]-o.cam[1], dz=p[2]-o.cam[2];
    float vx=dx*o.right[0]+dy*o.right[1]+dz*o.right[2];
    float vy=dx*o.up[0]+dy*o.up[1]+dz*o.up[2];
    float zz=dx*o.fwd[0]+dy*o.fwd[1]+dz*o.fwd[2];
    *z=zz;
    if (!(zz>0.1f) || !is_finite_f(zz)) return false;
    float nx=vx*o.f/o.aspect/zz, ny=vy*o.f/zz;
    *sx=(nx*0.5f+0.5f)*o.W+o.vx;
    *sy=(-ny*0.5f+0.5f)*o.H+o.vy;
    return is_finite_f(*sx)&&is_finite_f(*sy);
}

/* D1 MINMAX olcumu D1e ile supersede edildi (180 birim yedek) */
static void fazd1_measure(void) { return; }

/* ================= P5: liste sagligi ================= */
struct P5Info { uint32_t bas, ilk; int toplam, gecerli; const char* kesme; };

static P5Info p5_scan(uint8_t* base)
{
    P5Info r{};
    r.bas = rd32(base + 0x273E80);
    r.ilk = r.bas;
    r.kesme = "null_bas";
    if (!r.bas) return r;
    void* first = (void*)(uintptr_t)r.bas;
    void* it = first;
    const int CAP = 512;
    for (int i=0; i<CAP; i++) {
        void* next = nullptr;
        __try { next = g_ent_next ? g_ent_next(it) : nullptr; }
        __except(EXCEPTION_EXECUTE_HANDLER) { r.kesme = "exc"; break; }
        r.toplam++;
        float p[3];
        if (d1_read_pos(it,p)) r.gecerli++;
        if (!next) { r.kesme = "null"; break; }
        if (next == it) { r.kesme = "self"; break; }
        if (next == first) { r.kesme = "ring_ilk_adrese_donus"; break; }
        it = next;
        if (i == CAP-1) { r.kesme = "cap"; break; }
    }
    return r;
}

static void p5_head_candidates(uint8_t* base)
{
    int hits=0;
    for (int d=-0x40; d<=0x40; d+=4) {
        uint32_t val = rd32(base + 0x273E80 + d);
        if (!val) continue;
        float p[3];
        if (!d1_read_pos((void*)(uintptr_t)val,p)) continue;
        hits++;
        if (hits<=8) Note("[P5] aday_ofs=0x%X val=0x%08X gecerli=1", (unsigned)(0x273E80+d), val);
    }
    Note("[P5] bas_tarama aralik=0x273E80+-0x40 gecerli_aday=%d", hits);
}

static void p5_tick(uint8_t* base)
{
    static bool s_done=false;
    if (s_done) return;
    s_done=true;
    P5Info r = p5_scan(base);
    float hp[3]; bool headOk = d1_read_pos((void*)(uintptr_t)r.ilk,hp);
    Note("[P5] bas=0x%08X ilk=0x%08X ilk_gecerli=%d toplam=%d gecerli=%d kesme=%s",
         r.bas,r.ilk,headOk?1:0,r.toplam,r.gecerli,r.kesme);
    if (r.toplam < 10) p5_head_candidates(base);
    Note("[P5] P5 bas=0x%08X ilk=0x%08X toplam=%d gecerli=%d kesme=%s",
         r.bas,r.ilk,r.toplam,r.gecerli,r.kesme);
}

/* ================= C: oyuncu imzasi (alan taramasi + puan + hareket) =================
   Kilitlenmis yon/cam/fov AYNEN korunur. Pozisyon +0x10 /1024, INT_MIN/(0,0,0) gecersiz. */

struct CInfo {
    uint8_t* ent = nullptr;
    int score = 0, hp = -1, team = -1, type = -1;
    bool live = false, staticPlayer = false;
    float sp[4][3] = {};
    int spN = 0;
    float maxMove = 0.f;
};

static CInfo    g_cinfo[64] = {};
static int      g_cN = 0;
static bool     g_cScanned = false, g_cScored = false, g_cMotionDone = false;
static int      g_cModelOfs = -1, g_cHpOfs = -1, g_cTeamOfs = -1, g_cTypeOfs = -1;
static uint32_t g_cModelVal = 0;
static int      g_cCandN = 0, g_cLiveN = 0, g_cStaticN = 0, g_cStaticPlayerN = 0, g_cDroppedN = 0;

static int c_popcnt(uint32_t v)
{
    int n=0; while(v) { n += (int)(v&1u); v>>=1; }
    return n;
}

static bool c_read32(uint8_t* p, uint32_t& v)
{
    v=0;
    if (!p) return false;
    __try { memcpy(&v,p,4); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

/* Exact modul/heap araliklari: VirtualQuery tek basina stack/segment tuter,
   bu yuzden Toolhelp modul sinirlari + HeapWalk busy bloklari kullanilir. */
struct CRange { uint32_t a, b; }; /* [a,b) */
static CRange   s_cr[32768];
static int      s_crN = 0;

static void c_addRange(uint32_t a, uint32_t b)
{
    if (b <= a || a == 0) return;
    if (s_crN < (int)(sizeof(s_cr)/sizeof(s_cr[0]))) s_cr[s_crN++] = {a,b};
}

static int c_rangeCmp(const void* x, const void* y)
{
    const CRange* A=(const CRange*)x, *B=(const CRange*)y;
    return (A->a < B->a)?-1:(A->a > B->a)?1:0;
}

static void c_buildPtrRanges(void)
{
    s_crN = 0;
    __try {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32, GetCurrentProcessId());
        if (snap != INVALID_HANDLE_VALUE) {
            MODULEENTRY32 me{}; me.dwSize = sizeof(me);
            if (Module32First(snap, &me)) {
                do {
                    uint64_t a = (uint64_t)(uintptr_t)me.modBaseAddr;
                    uint64_t b = a + (uint64_t)me.modBaseSize;
                    if (b <= 0xFFFFFFFFull) c_addRange((uint32_t)a,(uint32_t)b);
                } while (Module32Next(snap, &me));
            }
            CloseHandle(snap);
        }
        DWORD hN = GetProcessHeaps(0, nullptr);
        if (hN > 0 && hN < 256) {
            HANDLE* heaps = (HANDLE*)malloc((size_t)hN * sizeof(HANDLE));
            if (heaps) {
                if (GetProcessHeaps(hN, heaps) == hN) {
                    for (DWORD i=0;i<hN;i++) {
                        HANDLE h = heaps[i];
                        if (!HeapLock(h)) continue;
                        PROCESS_HEAP_ENTRY he{}; /* lpData=NULL -> ilk girdi */
                        int guard = 0;
                        while (HeapWalk(h, &he) && guard++ < 80000) {
                            if ((he.wFlags & PROCESS_HEAP_ENTRY_BUSY) && he.lpData && he.cbData > 0) {
                                uint64_t a = (uint64_t)(uintptr_t)he.lpData;
                                uint64_t b = a + (uint64_t)he.cbData;
                                if (b <= 0xFFFFFFFFull) c_addRange((uint32_t)a,(uint32_t)b);
                            }
                        }
                        HeapUnlock(h);
                    }
                }
                free(heaps);
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {}

    if (s_crN > 1) qsort(s_cr, s_crN, sizeof(CRange), c_rangeCmp);
    int m = 0;
    for (int i=0;i<s_crN;i++) {
        if (m > 0 && s_cr[i].a <= s_cr[m-1].b) {
            if (s_cr[i].b > s_cr[m-1].b) s_cr[m-1].b = s_cr[i].b;
        } else s_cr[m++] = s_cr[i];
    }
    s_crN = m;
}

/* Ozel heap / VirtualAlloc arenasi: MEM_IMAGE veya MEM_PRIVATE+PAGE_READWRITE,
   ancak thread stack'i (PAGE_GUARD) dislanir. */
static bool c_vqPtr(uint32_t v)
{
    MEMORY_BASIC_INFORMATION mbi{};
    __try {
        if (!VirtualQuery((LPCVOID)(uintptr_t)v, &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if (mbi.Type == MEM_IMAGE) return true;
        if (mbi.Type == MEM_PRIVATE && mbi.Protect == PAGE_READWRITE) {
            uintptr_t limit = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
            MEMORY_BASIC_INFORMATION t{};
            uintptr_t a = (uintptr_t)mbi.AllocationBase;
            for (int i=0; i<64 && a < limit; i++) {
                if (!VirtualQuery((LPCVOID)a, &t, sizeof(t))) break;
                if ((t.State==MEM_COMMIT || t.State==MEM_RESERVE) && (t.Protect & PAGE_GUARD)) return false;
                uintptr_t nx = (uintptr_t)t.BaseAddress + t.RegionSize;
                if (nx <= a) break;
                a = nx;
            }
            return true;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    return false;
}

static bool c_isVirtualHeapOrModule(uint32_t v)
{
    static std::map<uint32_t,bool> s_cache;
    auto it = s_cache.find(v);
    if (it != s_cache.end()) return it->second;
    bool ok = c_vqPtr(v);
    if (s_cache.size() < 8192) s_cache[v] = ok;
    return ok;
}

static bool c_isPtrRange(uint32_t v)
{
    if (v < 0x10000u || (v & 3u) != 0 || c_popcnt(v) < 3) return false;
    int lo=0, hi=s_crN-1;
    while (lo <= hi) {
        int mid=(lo+hi)>>1;
        if (v < s_cr[mid].a) hi=mid-1;
        else if (v >= s_cr[mid].b) lo=mid+1;
        else return true;
    }
    return c_isVirtualHeapOrModule(v);
}

struct CFieldCand { int ofs, distinct, extra; };

struct CValCand { int ofs, valid, distinct, tier, sep, inValid; };

static void c_scan_fields(void)
{
    if (g_cScanned) return;
    static bool s_rangesBuilt=false;
    if (!s_rangesBuilt) { s_rangesBuilt=true; c_buildPtrRanges(); }
    int idx[64], n=0;
    for (int i=0;i<g_candN && i<64;i++) {
        float p[3];
        if (!d1_read_pos(g_cands[i].ent,p)) continue;
        idx[n]=i; g_cinfo[n].ent=(uint8_t*)g_cands[i].ent; n++;
    }
    if (n < 3) return;
    g_cScanned=true;
    g_cN=n;

    static uint8_t s_buf[64][0x400];
    for (int j=0;j<n;j++) {
        memset(s_buf[j],0,0x400);
        __try { memcpy(s_buf[j],(uint8_t*)g_cands[idx[j]].ent,0x400); }
        __except(EXCEPTION_EXECUTE_HANDLER) {}
    }

    CFieldCand mc[256], yc[256];
    CValCand hc[256], tc[256];
    int mN=0,hN=0,tN=0,yN=0;

    /* model grubu her dugumde model_ofs'den okunur (dongudeki ofs degil!) */
    uint32_t mval[64];
    for (int j=0;j<n;j++) {
        mval[j]=0;
        if (g_cModelOfs>=0 && g_cModelOfs+4<=0x400) memcpy(&mval[j], s_buf[j]+g_cModelOfs, 4);
    }
    int inCntAll=0;
    for (int j=0;j<n;j++) if (mval[j]==g_cModelVal) inCntAll++;
    struct CInDiag { int ofs, hpIn, tmIn; uint32_t hpV[8], tmV[8]; };
    CInDiag diag[256]; int diagN=0;

    for (int o=0; o<0x400; o+=4) {
        uint32_t vals[64];
        for (int j=0;j<n;j++) memcpy(&vals[j], s_buf[j]+o, 4);

        /* 1) model: exact modul/heap pointer, 4-hizalI, >=3 dugumde ayni deger */
        int bestRep=0; uint32_t bestVal=0;
        for (int j=0;j<n;j++) {
            uint32_t v=vals[j];
            if (!c_isPtrRange(v)) continue;
            int rep=0;
            for (int k=0;k<n;k++) if (vals[k]==v) rep++;
            if (rep>bestRep || (rep==bestRep && rep>0 && v<bestVal)) { bestRep=rep; bestVal=v; }
        }
        if (bestRep>=3) { mc[mN++]={(int)o,bestRep,(int)bestVal};
            Note("[C1-SCAN] model ofs=0x%X tekrar=%d val=0x%08X", (unsigned)o,bestRep,(unsigned)bestVal); }

        /* 2/3) hp (1..100) ve team (0..8): once tum dugumler strict,
           yoksa model grubunda tam + ayirt edici, yoksa >=%60 kapsam */
        int oDiag = diagN;
        if (oDiag < 256) { diag[oDiag]={(int)o,0,0,{},{}}; }
        for (int kind=0; kind<2; kind++) {
            uint32_t lo = (kind==0)?1u:0u, hi = (kind==0)?100u:8u;
            uint32_t dvals[64]; int dN=0, inD=0;
            int valid=0, inCnt=0, inValid=0, outCnt=0, outValid=0;
            int64_t inSum=0, outSum=0;
            for (int j=0;j<n;j++) {
                bool inGrp = (g_cModelOfs>=0 && mval[j]==g_cModelVal);
                if (inGrp) inCnt++; else outCnt++;
                if (vals[j]>=lo && vals[j]<=hi) {
                    valid++;
                    if (inGrp) {
                        inValid++; inSum += (int64_t)vals[j];
                        bool f=false; for (int k=0;k<inD;k++) if (dvals[k]==vals[j]) { f=true; break; }
                        if (!f) dvals[inD++]=vals[j];
                    } else { outValid++; outSum += (int64_t)vals[j]; }
                    bool f=false; for (int k=0;k<dN;k++) if (dvals[k]==vals[j]) { f=true; break; }
                    if (!f) dvals[dN++]=vals[j];
                }
            }
            int sep = (inCnt>0 && outCnt>0)
                ? abs((int)(100*inSum/inCnt) - (int)(100*outSum/outCnt)) : 0;
            if (oDiag < 256) {
                CInDiag& dg=diag[oDiag];
                if (kind==0) {
                    dg.hpIn = inValid;
                    for (int j=0,k=0;j<n && k<8;j++) if (mval[j]==g_cModelVal && vals[j]>=lo && vals[j]<=hi) dg.hpV[k++]=vals[j];
                } else {
                    dg.tmIn = inValid;
                    for (int j=0,k=0;j<n && k<8;j++) if (mval[j]==g_cModelVal && vals[j]>=lo && vals[j]<=hi) dg.tmV[k++]=vals[j];
                }
            }
            if (dN < 2 || inD < 2) continue;
            int tier = -1;
            if (valid == n) tier = 0;                                     /* tum dugumler */
            else if (inCnt>=3 && inValid==inCnt && outValid*10 < outCnt*8) tier = 1; /* oyuncu grubu ayirt edici */
            else if (valid*10 >= 6*n) tier = 2;                           /* >=%60 kapsam */
            else if (inCnt>=3 && inValid*10 >= 6*inCnt) tier = 3;         /* oyuncu grubu >=%60 */
            if (tier < 0) continue;
            CValCand cv{(int)o, valid, dN, tier, sep, inValid};
            if (kind==0) hc[hN++]=cv; else tc[tN++]=cv;
        }
        if (oDiag < 256) diagN++;

        /* 4) type/flags: az biti set (1..4), dugumler arasinda degisen */
        int popSum=0, bad=0;
        for (int j=0;j<n;j++) { int pc=c_popcnt(vals[j]); if (pc<1||pc>4) bad++; popSum+=pc; }
        if (bad==0) {
            int d=0; for (int j=0;j<n;j++) { bool f=false; for(int k=0;k<j;k++) if(vals[k]==vals[j]){f=true;break;} if(!f) d++; }
            if (d>=2) yc[yN++]={(int)o,d,popSum};
        }
    }

    /* model: <%40 tekrarli (oyuncu grubu) en yuksek tekrari tercih et */
    auto modelBetter = [n](const CFieldCand& A, const CFieldCand& B)->bool {
        bool pa = (A.distinct*10 < 4*n), pb = (B.distinct*10 < 4*n);
        if (pa != pb) return pa;
        if (A.distinct != B.distinct) return pa ? (A.distinct > B.distinct) : (A.distinct < B.distinct);
        return A.ofs < B.ofs;
    };
    auto valBetter = [](const CValCand& A, const CValCand& B)->bool {
        if (A.tier != B.tier) return A.tier < B.tier;
        if (A.tier == 1 && A.sep != B.sep) return A.sep > B.sep;
        if (A.tier == 3 && A.inValid != B.inValid) return A.inValid > B.inValid;
        if (A.distinct != B.distinct) return A.distinct > B.distinct;
        if (A.valid != B.valid) return A.valid > B.valid;
        return A.ofs < B.ofs;
    };
    auto typeBetter = [](const CFieldCand& A, const CFieldCand& B)->bool {
        if (A.extra != B.extra) return A.extra < B.extra;
        if (A.distinct != B.distinct) return A.distinct > B.distinct;
        return A.ofs < B.ofs;
    };
    std::sort(mc, mc+mN, modelBetter);
    std::sort(hc, hc+hN, valBetter);
    std::sort(tc, tc+tN, valBetter);
    std::sort(yc, yc+yN, typeBetter);
    if (mN>0) { g_cModelOfs=mc[0].ofs; g_cModelVal=(uint32_t)mc[0].extra; }
    if (hN>0) g_cHpOfs=hc[0].ofs;
    if (tN>0) g_cTeamOfs=tc[0].ofs;
    if (yN>0) g_cTypeOfs=yc[0].ofs;

    auto fmtList = [](char* dst, size_t cap, CFieldCand* a, int an, bool withRep)->void {
        dst[0]=0; int p=0; int show=an<3?an:3;
        for (int i=0;i<show;i++)
            p+=_snprintf_s(dst+p,cap-p,_TRUNCATE,"%s0x%X%s%d", i?",":"",(unsigned)a[i].ofs,
                           withRep?":":"", withRep?a[i].distinct:0);
    };
    auto fmtVal = [](char* dst, size_t cap, CValCand* a, int an)->void {
        dst[0]=0; int p=0; int show=an<3?an:3;
        for (int i=0;i<show;i++)
            p+=_snprintf_s(dst+p,cap-p,_TRUNCATE,"%s0x%X", i?",":"",(unsigned)a[i].ofs);
    };
    char mS[160]="",hS[128]="",tS[128]="",yS[128]="";
    fmtList(mS,sizeof(mS),mc,mN,true);
    fmtVal(hS,sizeof(hS),hc,hN);
    fmtVal(tS,sizeof(tS),tc,tN);
    fmtList(yS,sizeof(yS),yc,yN,false);
    Note("[C1] C1 model=(%s) hp=(%s) team=(%s) type=(%s) dugum=%d", mS,hS,tS,yS,n);
    Note("[C1-DETAY] aralik=%d model_ofs=0x%X model_val=0x%08X grp=%d/%d hp=%d/%d tier=%d team=%d/%d tier=%d",
         s_crN, g_cModelOfs<0?0u:(unsigned)g_cModelOfs, (unsigned)g_cModelVal, inCntAll, n,
         hN>0?hc[0].valid:0, n, hN>0?hc[0].tier:-1,
         tN>0?tc[0].valid:0, n, tN>0?tc[0].tier:-1);
    /* oyuncu grubundaki kucuk tamsayi adaylari (hp/team dogrulama) */
    std::sort(diag, diag+diagN, [](const CInDiag& A, const CInDiag& B)->bool {
        int a=A.hpIn+A.tmIn, b=B.hpIn+B.tmIn;
        return (a!=b)?(a>b):(A.ofs<B.ofs);
    });
    for (int i=0;i<diagN && i<5;i++) {
        CInDiag& dg=diag[i];
        if (dg.hpIn+dg.tmIn < 2) break;
        char hV[96]="",tV[96]=""; int p=0,q=0;
        for (int k=0;k<8 && dg.hpV[k];k++) p+=_snprintf_s(hV+p,sizeof(hV)-p,_TRUNCATE,"%s%u",k?",":"",dg.hpV[k]);
        for (int k=0;k<8 && dg.tmV[k];k++) q+=_snprintf_s(tV+q,sizeof(tV)-q,_TRUNCATE,"%s%u",k?",":"",dg.tmV[k]);
        Note("[C1-IN] ofs=0x%X hpIn=%d (%s) tmIn=%d (%s)", (unsigned)dg.ofs,dg.hpIn,hV,dg.tmIn,tV);
    }
}

static void c_score_fields(void)
{
    if (!g_cScanned || g_cScored) return;
    g_cScored=true;
    int hist[5]={0};
    for (int j=0;j<g_cN;j++) {
        uint8_t* ent=g_cinfo[j].ent;
        uint32_t v=0;
        int s=0, hp=-1, team=-1, type=-1;
        if (g_cModelOfs>=0 && c_read32(ent+g_cModelOfs,v) && v==g_cModelVal) s+=2;
        if (g_cHpOfs>=0 && c_read32(ent+g_cHpOfs,v) && v>=1u && v<=100u) { s+=1; hp=(int)v; }
        if (g_cTypeOfs>=0 && c_read32(ent+g_cTypeOfs,v)) {
            int pc=c_popcnt(v), freq=0;
            for (int k=0;k<g_cN;k++) { uint32_t w; if (c_read32(g_cinfo[k].ent+g_cTypeOfs,w) && w==v) freq++; }
            if (pc>=1 && pc<=4 && freq<=3) s+=1;
            type=(int)v;
        }
        if (g_cTeamOfs>=0 && c_read32(ent+g_cTeamOfs,v)) team=(int)v;
        g_cinfo[j].score=s; g_cinfo[j].hp=hp; g_cinfo[j].team=team; g_cinfo[j].type=type;
        hist[(s>=0&&s<=4)?s:4]++;
    }
    g_cCandN=0;
    for (int j=0;j<g_cN;j++) if (g_cinfo[j].score>=2) g_cCandN++;
    char dS[128]; dS[0]=0; int p=0;
    for (int k=0;k<=4;k++) p+=_snprintf_s(dS+p,sizeof(dS)-p,_TRUNCATE,"%s%d:%d",k?",":"",k,hist[k]);
    Note("[C2] C2 aday=%d skor_dagilim=(%s) toplam=%d oran=%.1f%%",
         g_cCandN,dS,g_cN,g_cN>0?(100.f*(float)g_cCandN/(float)g_cN):0.f);
}

static void c_motion_tick(void)
{
    if (!g_cScored || g_cMotionDone) return;
    static DWORD s_t0=0;
    DWORD now=GetTickCount();
    if (s_t0==0) s_t0=now;
    int want=(int)((now-s_t0)/500); if (want>3) want=3;
    for (int j=0;j<g_cN;j++) {
        if (g_cinfo[j].score<2) continue;
        for (int s=g_cinfo[j].spN; s<=want; s++) {
            float p[3];
            if (d1_read_pos(g_cinfo[j].ent,p)) memcpy(g_cinfo[j].sp[s],p,12);
            else if (s>0) memcpy(g_cinfo[j].sp[s],g_cinfo[j].sp[s-1],12);
            else memset(g_cinfo[j].sp[s],0,12);
            g_cinfo[j].spN=s+1;
        }
    }
    if (want<3) return;
    g_cMotionDone=true;
    g_cLiveN=0; g_cStaticN=0; g_cStaticPlayerN=0;
    for (int j=0;j<g_cN;j++) {
        CInfo& c=g_cinfo[j];
        if (c.score<2) continue;
        float mv=0.f;
        for (int a=0;a<c.spN;a++) for (int b=a+1;b<c.spN;b++) {
            float dx=c.sp[a][0]-c.sp[b][0],dy=c.sp[a][1]-c.sp[b][1],dz=c.sp[a][2]-c.sp[b][2];
            float d=sqrtf(dx*dx+dy*dy+dz*dz);
            if (is_finite_f(d) && d>mv) mv=d;
        }
        c.maxMove=mv;
        c.live=(mv>5.f);
        c.staticPlayer=(!c.live && c.score==3);
        if (c.live) g_cLiveN++; else { g_cStaticN++; if (c.staticPlayer) g_cStaticPlayerN++; }
    }
    Note("[C3] C3 canli=%d statik=%d diger_duragan=%d aday=%d ornek_hareket=%.2f",
         g_cLiveN,g_cStaticPlayerN,g_cStaticN-g_cStaticPlayerN,g_cCandN,
         g_cCandN>0?g_cinfo[0].maxMove:0.f);
}

static void c_tick(void)
{
    c_scan_fields();
    c_score_fields();
    c_motion_tick();
}

static void d1d2d3_draw(void)
{
    LARGE_INTEGER q0{},q1{},freq{};
    static LARGE_INTEGER s_freq{};
    if (s_freq.QuadPart==0) QueryPerformanceFrequency(&s_freq);
    freq=s_freq;
    QueryPerformanceCounter(&q0);

    /* P0..P5: her karede calisir (F'den bagimsiz) */
    D1Proj pr;
    bool havePr = false;
    uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
    if (g_c2done && g_d05aLogged && g_d05ArtisOk) {
        havePr = d1e_setup(pr);
        if (base) p5_tick(base);
        c_tick(); /* C1..C3: imza taramasi + puan + hareket */
    }

    static bool s_fWas=false;
    bool fDown=(GetAsyncKeyState('F')&0x8000)!=0;
    if (!fDown) { s_fWas=false; return; }
    if (!s_fWas) { s_fWas=true; Note("[D1e] F=basili (menu bagimsiz) gate=%s secilen=%s", g_eGate,g_eSecilen); }
    /* MATRIS_YANLIS ise cizim yapilmaz */
    if (!havePr || !base) return;
    uint32_t camPtr=rd32(base+0x252088), plrPtr=rd32(base+0x252124);

    struct Box { float bx,by,top,w,h,dist; uint32_t addr; bool dot; bool live; int score,hp,team; };
    Box boxes[64]; int bn=0, kutuN=0, dotN=0;
    int aday=0, gecen=0, arka=0, dup=0, kendi=0, ekran=0, mesafe=0, dusen=0;

    for (int i=0;i<g_candN && i<64;i++) {
        void* ent=g_cands[i].ent;
        float p[3];
        if (!d1_read_pos(ent,p)) continue;
        aday++;
        uint32_t addr=(uint32_t)(uintptr_t)ent;
        if (ent==(void*)(uintptr_t)camPtr || ent==(void*)(uintptr_t)plrPtr) { kendi++; continue; }

        float sx,sy,z;
        if (!d1_project(pr,p,&sx,&sy,&z)) { arka++; continue; }
        float dx=p[0]-pr.cam[0], dy=p[1]-pr.cam[1], dz=p[2]-pr.cam[2];
        float dist=sqrtf(dx*dx+dy*dy+dz*dz);
        if (!is_finite_f(dist)||dist<0.5f||dist>20000.f) { mesafe++; continue; }

        /* P3: v_view.z uzerinden 180 birim yedek yukseklik */
        const float hUnit=180.f;
        float tp[3]={p[0],p[1],p[2]+hUnit};
        float tx,ty,tz;
        if (!d1_project(pr,tp,&tx,&ty,&tz)) { arka++; continue; }
        float hpx=fabsf(sy-ty);
        bool dot = (hpx < 8.f);
        float wpx = hpx*0.50f; if (wpx < 8.f) wpx = 8.f;
        float half=wpx*0.5f;
        float L=dot?sx-1.5f:sx-half, R=dot?sx+1.5f:sx+half;
        float T=dot?sy-1.5f:ty, B=dot?sy+1.5f:sy;
        if (R<pr.vx || L>pr.vx+pr.W || B<pr.vy || T>pr.vy+pr.H) { ekran++; continue; }

        bool isDup=false;
        for (int k=0;k<bn;k++) {
            float ddx=boxes[k].bx-sx, ddy=boxes[k].by-sy;
            if (boxes[k].addr==addr || sqrtf(ddx*ddx+ddy*ddy)<3.f) { isDup=true; break; }
        }
        if (isDup) { dup++; continue; }
        /* C2/C4: skor>=2 olan oyuncu adaylari, dekoratifler dusurulur */
        int score=0, hp=-1, team=-1;
        bool live=false;
        for (int j=0;j<g_cN;j++) {
            if (g_cinfo[j].ent==ent) {
                score=g_cinfo[j].score; hp=g_cinfo[j].hp; team=g_cinfo[j].team; live=g_cinfo[j].live;
                break;
            }
        }
        if (score<2) { dusen++; continue; }
        if (bn<64) { Box o{sx,sy,ty,wpx,hpx,dist,addr,dot,live,score,hp,team}; boxes[bn++]=o; if(dot) dotN++; else kutuN++; }
        else dup++;
    }
    gecen=bn;

    QueryPerformanceCounter(&q1);
    double hookMs = (freq.QuadPart>0)?(1000.0*(double)(q1.QuadPart-q0.QuadPart)/(double)freq.QuadPart):0.0;

    int drawnLive=0, drawnStatic=0;
    for (int k=0;k<bn;k++) { if (boxes[k].live) drawnLive++; else drawnStatic++; }

    ImDrawList* dl=ImGui::GetForegroundDrawList();
    if (dl) {
        const ImU32 dim=IM_COL32(0,255,180,110);
        const ImU32 hudCol=IM_COL32(0,255,180,255);
        for (int k=0;k<bn;k++) {
            Box& o=boxes[k];
            /* C4/C5: canli vurgu, statik soluk; team iki renkten biri */
            ImU32 col = o.live
                ? ((o.team==0)?IM_COL32(0,255,180,255) : IM_COL32(255,140,60,255))
                : ((o.team==0)?IM_COL32(0,120,90,140)  : IM_COL32(130,70,30,140));
            /* 3 px nokta (cap 1.5 px) */
            if (o.dot) { dl->AddCircle(ImVec2(o.bx,o.by), 1.5f, col, 8, 1.f); continue; }
            dl->AddRect(ImVec2(o.bx-o.w*0.5f,o.top), ImVec2(o.bx+o.w*0.5f,o.by), col, 0.f, 0, 1.f);
            /* snapline: ekran alt-ortasi -> kutu alt-ortasi */
            dl->AddLine(ImVec2(pr.vx+pr.W*0.5f,pr.vy+pr.H), ImVec2(o.bx,o.by), dim, 1.f);
            char distTxt[48];
            _snprintf_s(distTxt,sizeof(distTxt),_TRUNCATE,"%dm hp?%d",(int)(o.dist/100.f),o.hp);
            dl->AddText(ImVec2(o.bx-o.w*0.5f,o.by+2.f), col, distTxt);
            char nm[24]; _snprintf_s(nm,sizeof(nm),_TRUNCATE,"%04X tm?%d",(o.addr&0xFFFFu),o.team);
            dl->AddText(ImVec2(o.bx-o.w*0.5f,o.top-12.f), col, nm);
        }
        char hud[224];
        _snprintf_s(hud,sizeof(hud),_TRUNCATE,
            "[%s] aday=%d canli=%d statik=%d cizilen=%d dusen=%d hook=%.3fms",
            g_eGate,aday,drawnLive,drawnStatic,bn,dusen,hookMs);
        dl->AddText(ImVec2(pr.vx+6.f,pr.vy+6.f), hudCol, hud);
    }
    g_d2drawn=bn;

    /* P3: en yakin 3 / en uzak 3 h_px, mono=1, oran hatasi <%25 */
    static bool s_p3done=false;
    static bool s_p4done=false;
    if (!s_p3done && bn>=6) {
        s_p3done=true;
        Box sb[64]; memcpy(sb,boxes,sizeof(Box)*bn);
        for (int i=0;i<bn;i++) for (int j=i+1;j<bn;j++)
            if (sb[j].dist<sb[i].dist) { Box t=sb[i]; sb[i]=sb[j]; sb[j]=t; }
        double nH=0,fH=0,nD=0,fD=0;
        for (int i=0;i<3;i++) { nH+=sb[i].h; nD+=sb[i].dist; int q=bn-1-i; fH+=sb[q].h; fD+=sb[q].dist; }
        nH/=3.0; fH/=3.0; nD/=3.0; fD/=3.0;
        float oranH=(fH>0.0001)?(float)(nH/fH):0.f;
        float oranD=(nD>0.0001)?(float)(fD/nD):0.f;
        float oranHata=(oranD>0.0001f)?fabsf(oranH-oranD)/oranD:9999.f;
        int mono=(nH>fH)?1:0;
        Note("[P3] cizilen=%d h_yakin=%.2f h_uzak=%.2f d_yakin=%.1f d_uzak=%.1f mono=%d oran_hata=%.4f kutu=%d nokta=%d",
             bn,(float)nH,(float)fH,(float)nD,(float)fD,mono,oranHata,kutuN,dotN);
    }
    if (!s_p4done) {
        s_p4done=true;
        Note("[P4] aday=%d gecen=%d arka=%d dup=%d kendi=%d ekran=%d mesafe=%d",
             aday,gecen,arka,dup,kendi,ekran,mesafe);
    }
    /* C4/C5 kanit */
    static bool s_c4zero=false, s_c4ok=false;
    if (g_cScored && !s_c4ok && (bn>0 || !s_c4zero)) {
        if (bn>0) s_c4ok=true; else s_c4zero=true;
        Note("[C4] C4 cizilen=%d canli=%d statik=%d dusen=%d", bn,drawnLive,drawnStatic,dusen);
        char hpS[160]="", tmS[160]=""; int hp=0,tm=0;
        int show=bn<8?bn:8;
        for (int k=0;k<show;k++) {
            hp+=_snprintf_s(hpS+hp,sizeof(hpS)-hp,_TRUNCATE,"%s%d",k?",":"",boxes[k].hp);
            tm+=_snprintf_s(tmS+tm,sizeof(tmS)-tm,_TRUNCATE,"%s%d",k?",":"",boxes[k].team);
        }
        Note("[C5] C5 hp_ofs=0x%X team_ofs=0x%X ornek_hp=(%s) ornek_team=(%s) etiket=aday",
             g_cHpOfs<0?0u:(unsigned)g_cHpOfs, g_cTeamOfs<0?0u:(unsigned)g_cTeamOfs,
             hpS,tmS);
    }
}


/* D1+D2+D3 bloke (D0.5g projeksiyonu degistirilmez) */
static void fazd_d0(void)
{
    if (g_d0done) return;
    if (!g_c2done) return; /* pos_src + adaylar hazir */

    uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
    if (!base) return;

    uint32_t meEnt  = rd32(base + 0x252098); /* ENGINE_VARS+0x928 */
    uint32_t camEnt = rd32(base + 0x252088); /* ENGINE_VARS+0x918 */
    auto readPos = [&](uint32_t ent, float out[3])->bool{
        if(!ent) return false;
        /* +3DC float (C1 kanitli) */
        float a[3]={rdflt((uint8_t*)(uintptr_t)ent+0x3DC), rdflt((uint8_t*)(uintptr_t)ent+0x3E0), rdflt((uint8_t*)(uintptr_t)ent+0x3E4)};
        bool aOk = is_finite_f(a[0])&&is_finite_f(a[1])&&is_finite_f(a[2]) && fabsf(a[0])<100000.f && fabsf(a[1])<100000.f && fabsf(a[2])<100000.f && (fabsf(a[0])+fabsf(a[1])+fabsf(a[2]) > 1.0f);
        if(aOk){ out[0]=a[0]; out[1]=a[1]; out[2]=a[2]; return true; }
        /* +28 int fixed-point /1024 (camera/legacy) */
        int32_t ix=0,iy=0,iz=0; sread((uint8_t*)(uintptr_t)ent+0x28,&ix,4); sread((uint8_t*)(uintptr_t)ent+0x2C,&iy,4); sread((uint8_t*)(uintptr_t)ent+0x30,&iz,4);
        float b[3]={ (float)ix/1024.f, (float)iy/1024.f, (float)iz/1024.f };
        bool bOk = is_finite_f(b[0])&&is_finite_f(b[1])&&is_finite_f(b[2]) && fabsf(b[0])<100000.f && fabsf(b[1])<100000.f && fabsf(b[2])<100000.f && (fabsf(b[0])+fabsf(b[1])+fabsf(b[2]) > 1.0f);
        if(bOk){ out[0]=b[0]; out[1]=b[1]; out[2]=b[2]; return true; }
        return false;
    };
    float me[3]={0,0,0}, camE[3]={0,0,0};
    bool meOk = readPos(meEnt, me);
    bool camEOk = readPos(camEnt, camE);


    uint32_t matVptr = rd32(base + 0x252174);
    uint32_t matPptr = rd32(base + 0x25217C);
    Mat4 V={}, P={};
    bool vOk = mat4_read(matVptr, V);
    bool pOk = mat4_read(matPptr, P);
    if (!vOk || !pOk) {
        static ULONGLONG s_last=0; ULONGLONG now=GetTickCount64();
        if(!s_last||(now-s_last)>2000){ s_last=now; Note("[D0] matris yok Vptr=%08X Pptr=%08X", (unsigned)matVptr,(unsigned)matPptr); }
        return;
    }

    D3DVIEWPORT9 vp={}; bool vpOk=false;
    if (g_dev9) { __try { vpOk = SUCCEEDED(g_dev9->GetViewport(&vp)); } __except(EXCEPTION_EXECUTE_HANDLER) { vpOk=false; } }
    if (!vpOk || vp.Width==0 || vp.Height==0) return;

    /* iki yerlesimle kamera konumu */
    float camA[3]; cam_from_view_row(V, camA);
    float camB[3]; cam_from_view_col(V, camB);
    bool refOk = (meOk || camEOk); float ref[3] = { meOk?me[0]:(camEOk?camE[0]:0), meOk?me[1]:(camEOk?camE[1]:0), meOk?me[2]:(camEOk?camE[2]:0) };
    auto dist3 = [&](float a[3], float b[3])->float{ float dx=a[0]-b[0],dy=a[1]-b[1],dz=a[2]-b[2]; return sqrtf(dx*dx+dy*dy+dz*dz); };
    float errA = refOk ? dist3(camA, ref) : 99999.f;
    float errB = refOk ? dist3(camB, ref) : 99999.f;

    const char* layoutFinal = "none";
    float camW[3]={0,0,0};
    int layoutIdx = 0;
    if (refOk && (errA <= 50.f || errB <= 50.f)) {
        if (errA <= errB) { layoutFinal="row"; camW[0]=camA[0];camW[1]=camA[1];camW[2]=camA[2]; layoutIdx=0; }
        else { layoutFinal="col"; camW[0]=camB[0];camW[1]=camB[1];camW[2]=camB[2]; layoutIdx=1; }
    } else {
        /* oteleme yok / tutmuyor -> me konumunu kamera al, matrisi yine de dene */
        layoutFinal = refOk ? "row(me-fallback)" : "row(no-ref)";
        camW[0]=refOk?ref[0]:camA[0]; camW[1]=refOk?ref[1]:camA[1]; camW[2]=refOk?ref[2]:camA[2]; layoutIdx=0;
    }

    /* merkez testi: ref (me) noktasini proje et */
    auto project = [&](float wx,float wy,float wz, bool row, float& sx,float& sy,float& wOut)->bool{
        float vv[4], vc[4];
        if(row){ mul_row(V,wx,wy,wz,1.f,vv); mul_row(P,vv[0],vv[1],vv[2],vv[3],vc); }
        else   { mul_col(V,wx,wy,wz,1.f,vv); mul_col(P,vv[0],vv[1],vv[2],vv[3],vc); }
        wOut = vc[3]; if(!(wOut>0.0001f) || !is_finite_f(wOut)) return false;
        float ndcx=vc[0]/wOut, ndcy=vc[1]/wOut;
        sx = (ndcx*0.5f+0.5f)*(float)vp.Width + (float)vp.X;
        sy = (-ndcy*0.5f+0.5f)*(float)vp.Height + (float)vp.Y;
        return is_finite_f(sx)&&is_finite_f(sy);
    };

    /* forward yonu: view matrisinden */
    float fwdR[3] = { V.m[2], V.m[6], V.m[10] };
    float fwdC[3] = { V.m[8], V.m[9], V.m[10] };
    float* fwd = (layoutIdx==0)?fwdR:fwdC;

    /* merkez test hedefi: camW + fwd*200 (me'yi merkez sanmak yanlis olabilir, kameradan ileri bakiyoruz) */
    float centerTarget[3] = { camW[0]+fwd[0]*200.f, camW[1]+fwd[1]*200.f, camW[2]+fwd[2]*200.f };
    float sx0=0,sy0=0,w0=0;
    bool centerOk = project(centerTarget[0],centerTarget[1],centerTarget[2], layoutIdx==0, sx0,sy0,w0);
    float cxp=(float)vp.X + (float)vp.Width*0.5f;
    float cyp=(float)vp.Y + (float)vp.Height*0.5f;
    float dxC = centerOk ? (sx0-cxp) : 9999.f;
    float dyC = centerOk ? (sy0-cyp) : 9999.f;

    /* eksen test: saga +100, yukari +100 (view-space eksenleri world'e cevir) */
    float rightR[3] = { V.m[0], V.m[4], V.m[8] }; /* row: 1. kolon world right */
    float upR[3]    = { V.m[1], V.m[5], V.m[9] };
    float rightCvec[3]= { V.m[0], V.m[1], V.m[2] }; /* col: 1. satir */
    float upCvec[3]   = { V.m[4], V.m[5], V.m[6] };
    float* right = (layoutIdx==0)?rightR:rightCvec;
    float* up    = (layoutIdx==0)?upR:upCvec;
    float sxR=0,syR=0,wR=0,sxU=0,syU=0,wU=0;
    bool okR = project(centerTarget[0]+right[0]*100.f,centerTarget[1]+right[1]*100.f,centerTarget[2]+right[2]*100.f, layoutIdx==0, sxR,syR,wR);
    bool okU = project(centerTarget[0]+up[0]*100.f,centerTarget[1]+up[1]*100.f,centerTarget[2]+up[2]*100.f, layoutIdx==0, sxU,syU,wU);
    bool yonOk = okR && okU && (sxR > sx0 + 5.f) && (syU < sy0 - 5.f);

    Note("[D0] me=(%.1f,%.1f,%.1f) camEnt=(%.1f,%.1f,%.1f) meOk=%d camOk=%d", me[0],me[1],me[2], camE[0],camE[1],camE[2], (int)meOk,(int)camEOk);
    Note("[D0] camA=(%.1f,%.1f,%.1f) errA=%.1f camB=(%.1f,%.1f,%.1f) errB=%.1f", camA[0],camA[1],camA[2],errA, camB[0],camB[1],camB[2],errB);
    Note("[D0] layout_final=%s cam_world=(%.1f,%.1f,%.1f) center_s=(%.1f,%.1f) dx=%.1f dy=%.1f yon_test=%s", layoutFinal, camW[0],camW[1],camW[2], sx0,sy0, dxC,dyC, yonOk?"GECTI":"GECMEDI");
    Note("[D0] yon detail: right_s=(%.1f,%.1f) up_s=(%.1f,%.1f) base=(%.1f,%.1f)", sxR,syR,sxU,syU,sx0,sy0);

    g_d0done = true;
    g_d0pass = (fabsf(dxC) < 20.f && fabsf(dyC) < 20.f); /* merkez yakin */
    g_d0layout = layoutIdx;
    g_d0cam[0]=camW[0]; g_d0cam[1]=camW[1]; g_d0cam[2]=camW[2];
    g_d0V=V; g_d0P=P; g_d0vp=vp;
    Note("[D0] gate=%s (merkez<20px ve layout secildi)", g_d0pass?"GECTI":"GECMEDI");
}

static void fazd_tick(void)
{
    /* D0/D0.5 kanit fazlari salt okuma: menu kapaliyken de calismali
       (onceki D05g kosusunda menu kapali oldugu icin hic cagrilmamisti). */
    fazb_resolve();
    if (!g_bResolved && !g_bResolveFail) return;
    fazc_c0();
    fazc_c1();
    fazc_c2();
    /* C3b manuel proj kaniti daha once alindi; D0 karar adimi */
    fazd_d0();
    fazd05c(); /* D0.5c: otelemeyi bagimsiz referanslarla kanitla */
    fazd05c_v3(); /* D0.5c-v3: VP + eksen permutasyonu */
    fazd05g(); /* D0.5g: 16.16 aci olcegi + kamera/varyant aramasi */
}

static void fazb_tick_body(void)
{
    static bool s_dbgOnce = false;
    if (!s_dbgOnce) { s_dbgOnce = true; Note("[B] tick armed open=%d fail=%d", (int)g_open, (int)g_bResolveFail); }
    if (!g_open) return;
    if (g_bResolveFail) return;
    static ULONGLONG s_last = 0;
    ULONGLONG now = GetTickCount64();
    if (s_last != 0 && (now - s_last) < 1000) return;
    s_last = now;

    g_bStep = 1;
    fazb_resolve();
    if (!g_bResolved || g_bResolveFail) {
        return;
    }

    g_bStep = 2;
    uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
    if (!base) { Note("[B] lib yok"); return; }

    g_bStep = 3;
    uint32_t viewAnchor = view_anchor(base);
    if (!viewAnchor) { Note("[B] view yok"); return; }

    g_bStep = 4;
    uint32_t head = rd32(base + 0x273E80);
    /* Halka: ilk dugume donunce dur. 512 guvenlik capi. */
    int kayit = 0;
    void* first = nullptr;
    void* it = (void*)(uintptr_t)head;
    void* headPtr = (void*)(uintptr_t)head;
    for (int i = 0; i < 512 && it; ++i) {
        if (!first) first = it;
        void* next = g_ent_next(it);
        kayit++;
        g_bStep = 5;
        if (!next) break; /* normalde yok ama guvenlik */
        if (next == first || next == headPtr) break; /* halka kapandi */
        if (next == it) break;
        /* halka ama first'e donmeyen garip durum: goruldu mu? basit kontrol */
        it = next;
    }

    g_bStep = 6;
    int px = 0, py = 0, pz = 0;
    int sx = 0, sy = 0, sz = 0;
    int hx = 0, hy = 0, hz = 0;
    int h68x = 0, h68y = 0, h68z = 0;
    void* fret = nullptr;
    void* sample = first;
    if (first) {
        void* it2 = first;
        for (int i = 0; i < 128 && it2; ++i) {
            Vec3 pos{ 0.f, 0.f, 0.f };
            g_bStep = 7;
            Vec3* rpos = g_vec_for_ent(&pos, it2);
            int ax = (int)pos.x, ay = (int)pos.y, az = (int)pos.z;
            bool nonzero = (ax != 0 || ay != 0 || az != 0);
            bool plausible = (ax > -500000 && ax < 500000 && ay > -500000 && ay < 500000 && az > -500000 && az < 500000);
            if (nonzero && plausible) {
                sample = it2;
                fret = (void*)rpos;
                px = ax; py = ay; pz = az;
                hx = (int)rd32((uint8_t*)it2 + 0x3DC);
                hy = (int)rd32((uint8_t*)it2 + 0x3E0);
                hz = (int)rd32((uint8_t*)it2 + 0x3E4);
                h68x = (int)rd32((uint8_t*)it2 + 0x68);
                h68y = (int)rd32((uint8_t*)it2 + 0x6C);
                h68z = (int)rd32((uint8_t*)it2 + 0x70);
                g_bStep = 8;
                Vec3 scr = pos;
                Vec3* r = g_vec_to_screen(&scr, (void*)(uintptr_t)viewAnchor);
                if (r) { sx = (int)r->x; sy = (int)r->y; sz = (int)r->z; }
                else   { sx = (int)scr.x; sy = (int)scr.y; sz = (int)scr.z; }
                break;
            }
            /* kayit icin son deneneni sakla (hepsi 0 ise ilk dugumu raporla) */
            if (i == 0) {
                sample = it2; fret = (void*)rpos; px = ax; py = ay; pz = az;
                hx = (int)rd32((uint8_t*)it2 + 0x3DC);
                hy = (int)rd32((uint8_t*)it2 + 0x3E0);
                hz = (int)rd32((uint8_t*)it2 + 0x3E4);
                h68x = (int)rd32((uint8_t*)it2 + 0x68);
                h68y = (int)rd32((uint8_t*)it2 + 0x6C);
                h68z = (int)rd32((uint8_t*)it2 + 0x70);
                /* proj de hesapla ki tani satiri tam olsun */
                g_bStep = 8;
                Vec3 scr = pos;
                Vec3* r = g_vec_to_screen(&scr, (void*)(uintptr_t)viewAnchor);
                if (r) { sx = (int)r->x; sy = (int)r->y; sz = (int)r->z; }
                else   { sx = (int)scr.x; sy = (int)scr.y; sz = (int)scr.z; }
            }
            void* next = g_ent_next(it2);
            if (!next || next == it2 || next == first || next == headPtr) break;
            it2 = next;
        }
    }
    g_bStep = 9;

    NoteLim("[B] kayit=%d ilk=%p f=%p konum=(%d,%d,%d) ham3DC=(%d,%d,%d) ham68=(%d,%d,%d) proj=(%d,%d,%d)",
            kayit, first, fret, px, py, pz, hx, hy, hz, h68x, h68y, h68z, sx, sy, sz);
}

static void fazb_tick(void)
{
    __try {
        g_bStep = 0;
        fazb_tick_body();
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        Note("[B] EXCEPTION step=%ld - tick durduruldu (imza/arguman/cagri guvensiz)", (long)g_bStep);
        g_bResolveFail = true; /* tekrar deneme yok */
    }
}



static void hex32(const unsigned char* b, char* o, int n)
{
    static const char* d = "0123456789ABCDEF";
    int j = 0;
    for (int i = 0; i < n; i++) {
        o[j++] = d[b[i] >> 4];
        o[j++] = d[b[i] & 15];
        o[j++] = (i % 8 == 7) ? '|' : ' ';
    }
    o[j] = 0;
}

/* --- A8 SABIT NOKTA (fixed-point) ---
   KANIT (log): 61440 = 60.000 FOV, 91029 = 88.896 pan, -3246 = -3.170 tilt,
   1500005 = 1464.849 -> hepsi 1024'un kati. Statik kanit: 1007D880
   `fild [ecx+28..3C] * (1/1024)`. Yani var tipi int32, 1.0 = 1024.
   OKUMA : a8f(ham)      = ham / 1024.0f          (float'a cevir - sadece gosterim)
   YAZMA : a8i_pan/tilt  = (int)(derece * 1024)   (ASLA float bit deseni yazma)
   BIRIM: DERECE (radyan degil) - 1006E1A0 Euler->matris * PI/180. */
#define A8_FIX 1024.0f
static float   a8f(int32_t h) { return (float)h / A8_FIX; }

/* pan 0..360 derece (wrap), tilt +-90 derece (clamp) */
static int32_t a8i_pan(float d)
{
    d = fmodf(d, 360.0f);
    if (d < 0.0f) d += 360.0f;
    return (int32_t)(d * A8_FIX + 0.5f);
}
static int32_t a8i_tilt(float d)
{
    if (d >  90.0f) d =  90.0f;
    if (d < -90.0f) d = -90.0f;
    return (int32_t)(d * A8_FIX + 0.5f);
}

/* p'den itibaren AYNI bellek bolgesinde kac bayt okunabilir.
   0xF8 dump'i nesne boyutuna kisitlamak icin (komsu heap bloguna tasmasin). */
static size_t region_left(const void* p)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (!p || !VirtualQuery(p, &mbi, sizeof(mbi))) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
    uintptr_t b = (uintptr_t)mbi.BaseAddress;
    return b + mbi.RegionSize - (uintptr_t)p;
}

/* Surum anahtari: acknex.dll dosya boyutu + ilk 8 bayt CRC32.
   offsets.ini: acknexVer=<boyut 8 hex>_<crc 8 hex>
   Uyusmazlik/eksik anahtar FAIL-CLOSED: read-only mod (ESP calisir,
   bayrak yazimi KAPALI) ve loga "ver mismatch" yazilir. */
static bool acknex_key_disk(char* out, size_t cap)
{
    if (!out || cap < 20) return false;
    HANDLE h = CreateFileA("C:\\zula\\Game\\acknex.dll", GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    unsigned char b[8] = {};
    DWORD rd = 0;
    bool ok = GetFileSizeEx(h, &sz) && ReadFile(h, b, 8, &rd, NULL) && rd == 8;
    CloseHandle(h);
    if (!ok || sz.QuadPart <= 0) return false;
    unsigned crc = crc32_8(b, 8);
    wsprintfA(out, "%08X_%08X", (unsigned)sz.QuadPart, crc);
    return true;
}

static bool acknex_ver_check(uint8_t* base)
{
    (void)base;
    char found[64] = "";
    bool haveDisk = acknex_key_disk(found, sizeof(found));

    char expect[96] = "";
    {
        std::ifstream f("C:\\zula\\offsets.ini");
        std::string line;
        while (std::getline(f, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
            if (line.rfind("acknexVer=", 0) == 0) {
                std::string v = line.substr(10);
                if (v.size() < sizeof(expect)) strcpy(expect, v.c_str());
                break;
            }
        }
    }
    if (!haveDisk) {
        Note("ver mismatch (acknex.dll diskte okunamadi) - read-only");
        return false;
    }
    if (!expect[0] || strcmp(expect, found) != 0) {
        Note("ver mismatch beklenen=%s bulunan=%s - read-only (ESP acik, bayrak yazimi kapali)",
             expect[0] ? expect : "<yok>", found);
        return false;
    }
    Note("[+] acknexVer uyustu: %s", found);
    return true;
}

static uint32_t g_ackHash = 0xFFFFFFFFu;
static DWORD    g_fullLast = 0;      /* full liste dump'i en az 30 sn'de bir */
static bool     g_ackVerOk = false;  /* surum denetimi bir kez yapilir */
static bool     g_verChecked = false;
bool cheat_ver_ok(void) { return g_ackVerOk; }

static void acknex_ver_once(uint8_t* base)
{
    if (g_verChecked) return;
    g_verChecked = true;
    g_ackVerOk = acknex_ver_check(base);
}

/* kamera blogu 0x00..0x1FF onceki goruntusu: degisen dword'leri yaz.
   Amac: fare hareket ederken hangi offset DEGISEYI bulmak (pan/tilt kaniti).
   TAHMIN YOK - sadece "bu offset degisti" log'u. */
static unsigned char g_camPrev[0x200];
static bool          g_camInit = false;
static int           g_camLogged = 0;
static DWORD         g_camLast = 0;

static void cam_dump(uint32_t camera, bool full)
{
    unsigned char cam[0x200];
    /* 0xF8 nesne boyutu; bolge siniri kisitlayici -> komsu heap bloguna
       okumayacagiz (yanlis offset kaynagi onlenir). */
    size_t avail = region_left((const void*)(uintptr_t)camera);
    size_t nread = (avail < 0xF8) ? avail : 0xF8;
    if (!camera || nread < 0x50 ||
        !sread((const void*)(uintptr_t)camera, cam, nread)) {
        if (full) Note("[acknex] cam %08X okunamadi (avail=%u)", camera, (unsigned)avail);
        return;
    }
    if (avail < 0xF8 && full)
        Note("[!] cam %08X bolge siniri %u < 0xF8 - dump kisitlandi",
             camera, (unsigned)avail);

    if (!g_camInit || full) {
        Note("[acknex] cam blogu %08X (dump %u bayt):", camera, (unsigned)nread);
        for (size_t r = 0; r < nread; r += 16) {
            char hx[112];
            int n = (int)((nread - r >= 16) ? 16 : (nread - r));
            hex32(cam + r, hx, n);
            Note("  +%03X: %s", (unsigned)r, hx);
        }
    } else {
        if (g_camLogged >= 40) return;              /* 40 olaydan sonra dur */
        DWORD now = GetTickCount();
        if (now - g_camLast < 2000) return;         /* 2 sn'de bir; prev guncellenmez -> degisim birikir */
        int nd = 0, tot = 0;
        int ndw = (int)(nread / 4);
        for (int i = 0; i < ndw; i++) {
            uint32_t nv, ov;
            memcpy(&nv, cam + i * 4, 4);
            memcpy(&ov, g_camPrev + i * 4, 4);
            if (nv == ov) continue;
            tot++;
            if (nd < 16) {
                /* fixed-point: ham int + /1024 (float bit deseni anlamsiz) */
                Note("  cam degisim +%03X: %08X->%08X  (%.4f -> %.4f)",
                     i * 4, ov, nv, a8f((int32_t)ov), a8f((int32_t)nv));
                nd++;
            }
        }
        if (!tot) return;                            /* degisim yok -> pencereyi harcama */
        g_camLast = now;
        g_camLogged++;
        if (tot > nd) Note("  cam toplam %d dword degisti (ilk %d yazildi)", tot, nd);
    }
    memcpy(g_camPrev, cam, sizeof(cam));
    g_camInit = true;
}

static void acknex_scan(bool force)
{
    HMODULE hm = GetModuleHandleA("acknex.dll");
    if (!hm) { if (force) Note("[-] acknex_scan: acknex.dll yok"); return; }
    uint8_t* base = (uint8_t*)hm;

    /* RVA stabilite: bir kez denetle. Uyusmazlik artik olumcul degil:
       read-only mod (ESP calisir, bayrak yazimi kapali), log: ver mismatch. */
    acknex_ver_once(base);

    uint32_t camera = rd32(base + 0x252088);
    uint32_t me     = rd32(base + 0x252098);
    uint32_t you    = rd32(base + 0x25209C);
    uint32_t player = rd32(base + 0x252124);
    uint32_t head   = rd32(base + 0x273E80);
    uint32_t mn     = rd32(base + 0x273E84);
    uint32_t mx     = rd32(base + 0x273E88);

    /* AKTIF VIEW ANCHOR (guncel ofset: ActiveView = base + 0x27FFB8):
       Tek kademe pointer: *(base+0x27FFB8) dogrudan VIEW obje adresidir.
       Slot kare sonunda sifirlandigi icin view_anchor() kararli yedek kullanir. */
    const char* avwSrc = "yok";
    uint32_t avw   = view_anchor_src(base, &avwSrc);
    uint32_t avwH  = avw ? rd32((const void*)(uintptr_t)avw) : 0;
    uint32_t avwFl = avw ? rd32((const void*)(uintptr_t)(avw + 0x1C)) : 0;

    /* deri blogu (D94..DC0) - obje listesi karsilastirmasinda da kullanilir */
    float deri[12] = {0};
    bool  deriOk = false;

    /* degisim imzasi: liste hic degismemisse tekrar loglama (spam yok) */
    uint32_t sig = 0, e = head;
    for (int i = 0; i < 8 && e; i++) {
        sig = sig * 31u + e + rd32((const void*)(uintptr_t)e);
        uint32_t nx = rd32((const void*)(uintptr_t)(e + 4));
        if (!nx || nx == e) break;
        e = nx;
    }
    if (!force && sig == g_ackHash) {
        /* liste degismemis: sadece kamera blogundaki degisen dword'ler loglanir
           (fare hareketi -> pan/tilt hangi offset? kanit buradan) */
        cam_dump(camera, false);
        return;
    }
    g_ackHash = sig;

    /* menu sahnesi surekli entity ekliyor -> full dump'i 30 sn ile sinirla (log spam yok) */
    if (!force && g_fullLast && (GetTickCount() - g_fullLast) < 30000) {
        Note("[acknex] liste DEGISTI head=%08X (full dump 30 sn beklemede)", head);
        cam_dump(camera, false);
        return;
    }
    g_fullLast = GetTickCount();

    Note("[acknex] === ASAMA 2 tarama base=%p ===", (void*)base);
    Note("[acknex] camera=%08X me=%08X you=%08X player=%08X", camera, me, you, player);
    Note("[acknex] head=%08X arena=[%08X,%08X)", head, mn, mx);

    /* view / proj matris pointer'lari (matrix = 4x4 float = 64 bayt) */
    uint32_t matV = rd32(base + 0x252174);
    uint32_t matP = rd32(base + 0x25217C);
    float m[16];
    if (matV && sread((const void*)(uintptr_t)matV, m, sizeof(m))) {
        Note("[acknex] matView %08X: %7.3f %7.3f %7.3f %7.3f %7.3f %7.3f %7.3f %7.3f",
             matV, m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7]);
        Note("               : %7.3f %7.3f %7.3f %7.3f %7.3f %7.3f %7.3f %7.3f",
             m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]);
    } else
        Note("[acknex] matView ptr=%08X okunamadi", matV);
    if (matP && sread((const void*)(uintptr_t)matP, m, sizeof(m))) {
        Note("[acknex] matProj %08X: %7.3f %7.3f %7.3f %7.3f %7.3f %7.3f %7.3f %7.3f",
             matP, m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7]);
        Note("                : %7.3f %7.3f %7.3f %7.3f %7.3f %7.3f %7.3f %7.3f",
             m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]);
    } else
        Note("[acknex] matProj ptr=%08X okunamadi", matP);

    /* kamera blogu 0x00..0x1FF: tam dump (sonrasinda sadece degisiklikler) */
    cam_dump(camera, true);

    /* VIEW (sinif 0x16, boyut 0xF8): +28..+3C = x,y,z | pan,tilt,roll
       kanit: 1007D880 -> fild [+28..+3C] * (1/1024); 1006E1A0 -> * (PI/180) + sin/cos
       yani int DEGERI /1024 = DERECE. (A8 radyan degil - statik kanit) */
    {
        uint32_t vws[3];
        const char* vnm[3];
        vws[0] = camera;              vnm[0] = "camera";
        vws[1] = rd32(base + 0x25208C); vnm[1] = "light_view";
        vws[2] = rd32(base + 0x252090); vnm[2] = "render_view";
        for (int v = 0; v < 3; v++) {
            int32_t iv[6];
            if (vws[v] && sread((const void*)(uintptr_t)(vws[v] + 0x28), iv, sizeof(iv))) {
                Note("[acknex] %s %08X +28 int: %d %d %d | %d %d %d",
                     vnm[v], vws[v], iv[0], iv[1], iv[2], iv[3], iv[4], iv[5]);
                Note("    /1024 = %.3f %.3f %.3f | %.3f %.3f %.3f  (birim: DERECE)",
                     iv[0] / 1024.0, iv[1] / 1024.0, iv[2] / 1024.0,
                     iv[3] / 1024.0, iv[4] / 1024.0, iv[5] / 1024.0);
            } else {
                Note("[acknex] %s = %08X okunamadi", vnm[v], vws[v]);
            }
        }

    /* GUNCEL (ofset.txt 2026-12-24): CameraPosX/Y/Z = base+0x27FC6C/70/74 (float).
       Eski deri blogu (0x271D94) bu surumde yok; deri karsilastirmalari devre disi. */
    {
        float cp[3] = {0,0,0};
        if (sread((const void*)(uintptr_t)(base + 0x27FC6C), cp, sizeof(cp))) {
            Note("[acknex] camPos 27FC6C: %.3f %.3f %.3f", cp[0], cp[1], cp[2]);
            memcpy(&deri[5], cp, sizeof(cp));
        } else
            Note("[acknex] camPos 27FC6C okunamadi");
    }
    deriOk = false;
    int32_t vp[4];
    if (sread((const void*)(uintptr_t)(base + 0x27FC54), vp, sizeof(vp)))
        Note("[acknex] viewport 27FC54: %d %d %d %d", vp[0], vp[1], vp[2], vp[3]);

    /* DERI KAYNAGI (disasm 10067057 + 100670AF):
       iki aday var - hangisi deri ile birebir ise YAZMA HEDEFI odur:
       (a) statik global [102660FC..104]  (x,y,z)
       (b) 0x38'lik dizi girisi, [giris]==1 = secili (x,y,z,pan,tilt,roll)
       SADECE OKU. */
    {
        float src3[3] = {0,0,0};
        if (sread((const void*)(uintptr_t)(base + 0x2660FC), src3, sizeof(src3)) && deriOk) {
            float w = 0;
            for (int k = 0; k < 3; k++) {
                float df = fabsf(src3[k] - deri[5 + k]);
                if (df > w) w = df;
            }
            Note("[acknex] kaynak 2660FC: %.3f %.3f %.3f | deri xyz fark max=%.4f -> %s",
                 src3[0], src3[1], src3[2], w, (w < 0.001f) ? "ESLESIYOR" : "eslesmiyor");
        }
        uint32_t blk = deriOk ? rd32(base + 0x264748) : 0; /* eski tani (deri ile birlikte devre disi) */
        if (blk) {
            uint32_t cnt = rd32((const void*)(uintptr_t)blk);
            uint32_t arr = rd32((const void*)(uintptr_t)(blk + 4));
            Note("[acknex] dizi 264748: blk=%08X count=%u arr=%08X", blk, cnt, arr);
            if (arr && cnt && cnt < 64) {
                for (uint32_t ei = 0; ei < cnt; ei++) {
                    uint32_t ep = arr + ei * 0x38u;
                    if (rd32((const void*)(uintptr_t)ep) != 1) continue;
                    float v[6] = {0};
                    if (sread((const void*)(uintptr_t)(ep + 4), v, sizeof(v)) && deriOk) {
                        float r[6] = { deri[5], deri[6], deri[7],
                                       deri[8], deri[9], deri[10] };
                        float w = 0;
                        for (int k = 0; k < 6; k++) {
                            float df = fabsf(v[k] - r[k]);
                            if (df > w) w = df;
                        }
                        Note("    dizi[%u] %08X sel=1: %.3f %.3f %.3f | %.3f %.3f %.3f  fark=%.4f -> %s",
                             ei, ep, v[0], v[1], v[2], v[3], v[4], v[5], w,
                             (w < 0.001f) ? "DERI ILE ESLESIYOR" : "eslesmiyor");
                    }
                }
            }
        }
    }

    /* GLOBAL FLIP TESTI: ayni adesi 5 kez, 20 ms arayla oku.
       Tarama icinde iki farkli deger cikti (3AF4760D -> 3AF381B1):
       global karede bir degisiyor mu, yoksa okuma sirasi mi? */
    {
        uint32_t g[5];
        uint32_t lastNz = 0;
        for (int i = 0; i < 5; i++) {
            g[i] = rd32(base + 0x27FFB8);
            if (g[i]) lastNz = g[i];
            if (i < 4) Sleep(20);
        }
        Note("[acknex] global poll: %08X %08X %08X %08X %08X",
             g[0], g[1], g[2], g[3], g[4]);
        bool flip = false;
        for (int i = 1; i < 5; i++) if (g[i] != g[0]) flip = true;
        if (flip) Note("[!!!] GLOBAL FLIP - 0x27FFB8 karede degisiyor");
        /* Ortadaki ornek degil, penceredeki son gecerli (sinif 0x16) ornek;
           hic yoksa kararli yedek zincir. Boylece ANCHOR BOS yanlis alarmi olmaz. */
        if (lastNz && (rd32((const void*)(uintptr_t)lastNz) >> 24) == 0x16) {
            avw = lastNz; avwSrc = "poll";
        } else {
            avw = view_anchor_src(base, &avwSrc);
        }
        avwH  = avw ? rd32((const void*)(uintptr_t)avw) : 0;
        avwFl = avw ? rd32((const void*)(uintptr_t)(avw + 0x1C)) : 0;
    }
    }   /* VIEW/deri/viewport blogu kapandi */

    /* EVRENSEL OBJE LISTESI (100670E6 kaniti): head = base + 0x260000, next = +0x04,
       [+0x1C] & 0x4000 = "aktif view" (100670F6: test dword [esi+1Ch],4000h).
       Aktif view objesi +28..+3C = x,y,z | pan,tilt,roll (int fixed-point, /1024 = DERECE),
       +48 = FOV (int, /1024 = derece; 1007B3E0 -> *PI/360 = yari-acI).

       UC DOGRULAMA (birincil kanit log'dan):
       (1) anchor globali ile liste uyuşuyor mu?
       (2) sinif 0x16 baska nesne var mi? 0x4000 tasiyanlar hangileri?
       (3) YAZMA HEDEFI: +0x04 == aktif_view olan node (owner). SADECE OKU. */
    {
        uint32_t o = rd32(base + 0x260000);
        int nobj = 0, nview = 0, ncls16 = 0, nflag4000 = 0;
        uint32_t owner = 0, ownerCls = 0;
        uint32_t cls16Seen[16]; int n16 = 0;
        for (int i = 0; i < 600 && o; i++) {
            uint32_t hdr = rd32((const void*)(uintptr_t)o);
            uint32_t fl  = rd32((const void*)(uintptr_t)(o + 0x1C));
            uint32_t cls = hdr >> 24;

            if (cls == 0x16) {
                ncls16++;
                if (n16 < 16) cls16Seen[n16++] = o;
            }
            if (fl & 0x4000) nflag4000++;

            /* (3) owner: next pointer'i aktif view'i gosteren node */
            if (avw && rd32((const void*)(uintptr_t)(o + 4)) == avw) {
                owner = o; ownerCls = cls;
            }

            /* (1)+(2) anchor ile ayni obje mi / 0x16 nesneleri */
            if (o == avw || (fl & 0x4000)) {
                int32_t iv[10];
                if (sread((const void*)(uintptr_t)(o + 0x28), iv, sizeof(iv))) {
                    Note("[acknex] VIEW %08X hdr=%08X cls=%X fl=%08X%s",
                         o, hdr, cls, fl, (o == avw) ? "  <= ANCHOR" : "");
                    Note("    ham: %d %d %d | %d %d %d  FOV48=%d  +4C=%d",
                         iv[0], iv[1], iv[2], iv[3], iv[4], iv[5], iv[8], iv[9]);
                    Note("    /1024: %.3f %.3f %.3f | %.3f %.3f %.3f  FOV=%.3f",
                         a8f(iv[0]), a8f(iv[1]), a8f(iv[2]),
                         a8f(iv[3]), a8f(iv[4]), a8f(iv[5]), a8f(iv[8]));

                    /* DERI ESLESMESI: deri[5..10] = x,y,z,pan,tilt,roll, deri[2]=FOV.
                       Hangi view birebir uyuyor? (otomatik kanit, tahmin yok) */
                    if (deriOk) {
                        float d[7] = { a8f(iv[0]), a8f(iv[1]), a8f(iv[2]),
                                       a8f(iv[3]), a8f(iv[4]), a8f(iv[5]), a8f(iv[8]) };
                        float r[7] = { deri[5], deri[6], deri[7],
                                       deri[8], deri[9], deri[10], deri[2] };
                        float worst = 0;
                        for (int k = 0; k < 7; k++) {
                            float df = fabsf(d[k] - r[k]);
                            if (df > worst) worst = df;
                        }
                        Note("    deri fark max=%.4f -> %s", worst,
                             (worst < 0.5f) ? "DERI ILE ESLESIYOR" : "eslesmiyor");
                    }
                    nview++;
                }
            }
            nobj++;
            uint32_t nx = rd32((const void*)(uintptr_t)(o + 4));
            if (!nx || nx == o) break;
            o = nx;
        }

        /* (1) ANCHOR DOGRULAMA: global tek kademe mi, listeyle ayni mi */
        Note("[acknex] ANCHOR base+27FFB8=%08X (%s)  hdr=%08X fl=%08X", avw, avwSrc, avwH, avwFl);
        if (!avw)
            Note("[!!!] ANCHOR BOS - aktif view yok, yazma IMKANSIZ");
        else if ((avwH >> 24) != 0x16)
            Note("[!!!] ANCHOR SINIF BEKLENIYOR 16, GELDI %X", avwH >> 24);
        else if (!(avwFl & 0x4000))
            Note("[!!!] ANCHOR 0x4000 TASMiyor - sinyal zayif");
        else
            Note("[+] ANCHOR TEYIT: cls=16 fl&4000 OK");

        /* (2) 0x16 sinif survey'i - hepsi +28..+4C ile (deri karsilastirmasi) */
        Note("[acknex] survey: %d node, %d cls16, %d flag4000, aktif view sayisi=%d",
             nobj, ncls16, nflag4000, nview);
        for (int i = 0; i < n16; i++) {
            uint32_t p = cls16Seen[i];
            int32_t iv[10] = {0};
            sread((const void*)(uintptr_t)(p + 0x28), iv, sizeof(iv));
            uint32_t pf = rd32((const void*)(uintptr_t)(p + 0x1C));
            /* wsprintfA %f DESTEKLEMEZ -> snprintf */
            char l[200];
            snprintf(l, sizeof(l),
                     "    0x16[%d] %08X fl=%08X%s pos %.1f %.1f %.1f ang %.1f %.1f FOV %.1f",
                     i, p, pf, (p == avw) ? " ANCHOR" : (pf & 0x4000) ? " F4000" : "      ",
                     a8f(iv[0]), a8f(iv[1]), a8f(iv[2]),
                     a8f(iv[3]), a8f(iv[4]), a8f(iv[8]));
            Note("%s", l);
            if (deriOk) {
                float d[7] = { a8f(iv[0]), a8f(iv[1]), a8f(iv[2]),
                               a8f(iv[3]), a8f(iv[4]), a8f(iv[5]), a8f(iv[8]) };
                float r[7] = { deri[5], deri[6], deri[7],
                               deri[8], deri[9], deri[10], deri[2] };
                float worst = 0;
                for (int k = 0; k < 7; k++) {
                    float df = fabsf(d[k] - r[k]);
                    if (df > worst) worst = df;
                }
                if (worst < 0.5f)
                    Note("      => DERI ILE ESLESIYOR (fark %.4f)", worst);
            }
        }

        /* (3) YAZMA HEDEFI - sadece oku, YAZMA YOK (Asama 4 oncesi) */
        if (owner) {
            int32_t iv[6] = {0,0,0,0,0,0};
            sread((const void*)(uintptr_t)(owner + 0x28), iv, sizeof(iv));
            Note("[acknex] OWNER(candidate) %08X cls=%X next==anchor", owner, ownerCls);
            Note("    +28 ham: %d %d %d | %d %d %d", iv[0], iv[1], iv[2], iv[3], iv[4], iv[5]);
            Note("    +28 /1024: %.3f %.3f %.3f | %.3f %.3f %.3f",
                 a8f(iv[0]), a8f(iv[1]), a8f(iv[2]), a8f(iv[3]), a8f(iv[4]), a8f(iv[5]));
            if (owner != camera)
                Note("    NOT: owner != camera EV (%08X)", camera);
            else
                Note("    owner == camera EV (%08X)", camera);
        } else {
            Note("[acknex] OWNER bulunamadi (hicbir node next==anchor degil)");
        }

        /* (4) ZINCIR YURUYUSU: camera +0x04 -> ... ve anchor +0x04 -> ...
           Kullanici teorisi: camera+0x04 aktif view'i takip eder.
           KANITLA: her halkanin hdr/cls/fl/+28 degerlerini yaz,
           anchor'a ulasilip ulasilamadigini isaretle. SADECE OKU. */
        {
            uint32_t c = camera;
            for (int h = 0; h < 4 && c; h++) {
                uint32_t nh = rd32((const void*)(uintptr_t)c);
                uint32_t nf = rd32((const void*)(uintptr_t)(c + 0x1C));
                int32_t  iv[6] = {0,0,0,0,0,0};
                sread((const void*)(uintptr_t)(c + 0x28), iv, sizeof(iv));
                char l[200];
                snprintf(l, sizeof(l),
                         "[acknex] zincir cam[%d] %08X cls=%02X fl=%08X%s%s pos %.1f %.1f %.1f ang %.1f %.1f",
                         h, c, nh >> 24, nf,
                         (c == avw) ? " <=ANCHOR" : "",
                         (c == camera) ? " <=CAMERA" : "",
                         a8f(iv[0]), a8f(iv[1]), a8f(iv[2]),
                         a8f(iv[3]), a8f(iv[4]));
                Note("%s", l);
                uint32_t nx = rd32((const void*)(uintptr_t)(c + 4));
                if (!nx || nx == c) { Note("[acknex] zincir cam[%d] sonlandi (+04=own/0)", h); break; }
                if (nx == avw) { Note("[acknex] zincir cam->anchor: EVET (halka %d)", h + 1); break; }
                c = nx;
            }
            if (avw) {
                uint32_t a = avw;
                for (int h = 0; h < 3 && a; h++) {
                    uint32_t nh = rd32((const void*)(uintptr_t)a);
                    uint32_t nf = rd32((const void*)(uintptr_t)(a + 0x1C));
                    int32_t  iv[6] = {0,0,0,0,0,0};
                    sread((const void*)(uintptr_t)(a + 0x28), iv, sizeof(iv));
                    char l[200];
                    snprintf(l, sizeof(l),
                             "[acknex] zincir anc[%d] %08X cls=%02X fl=%08X pos %.1f %.1f %.1f ang %.1f %.1f",
                             h, a, nh >> 24, nf,
                             a8f(iv[0]), a8f(iv[1]), a8f(iv[2]),
                             a8f(iv[3]), a8f(iv[4]));
                    Note("%s", l);
                    uint32_t nx = rd32((const void*)(uintptr_t)(a + 4));
                    if (!nx || nx == a) { Note("[acknex] zincir anc[%d] sonlandi (+04=own/0)", h); break; }
                    a = nx;
                }
            }
        }
    }

    /* entity listesi: en fazla 32 node */
    unsigned char raw[64];
    char hx[112];
    int cnt = 0;

    /* kamera pozisyonu (aktif view +28, fixed-point) -> mesafe hesabi */
    float camx = 0, camy = 0, camz = 0;
    bool camOk = false;
    if (avw) {
        int32_t iv[3];
        if (sread((const void*)(uintptr_t)(avw + 0x28), iv, sizeof(iv))) {
            camx = a8f(iv[0]); camy = a8f(iv[1]); camz = a8f(iv[2]);
            camOk = true;
        }
    }
    Note("[acknex] kamera pos (anchor +28 /1024): %s%.3f %.3f %.3f",
         camOk ? "" : "OKUNAMADI ", camx, camy, camz);
    Note("[acknex] player global = %08X  me=%08X  you=%08X", player, me, you);

    e = head;
    for (int i = 0; i < 32 && e; i++) {
        if (mn && (e < mn || e >= mx)) { Note("[-] E%d %08X arena disi - duruldu", i, e); break; }
        uint32_t hdr = 0, nxt = 0;
        if (!sread((const void*)(uintptr_t)e, &hdr, 4) ||
            !sread((const void*)(uintptr_t)(e + 4), &nxt, 4)) {
            Note("[-] E%d %08X okunamadi - duruldu", i, e);
            break;
        }
        uint32_t flags = rd32((const void*)(uintptr_t)(e + 0x1C));

        /* (a) ptr + sinif bayti + flags */
        Note("E%d addr=%08X cls=%02X hdr=%08X fl=%08X next=%08X",
             i, e, (unsigned)(hdr >> 24), hdr, flags, nxt);

        /* (b) +28 alani (VIEW tipi fixed-point) - ham ve /1024 */
        int32_t iv[6] = {0,0,0,0,0,0};
        bool posOk = sread((const void*)(uintptr_t)(e + 0x28), iv, sizeof(iv));
        if (posOk) {
            Note("    +28 ham: %d %d %d | %d %d %d", iv[0], iv[1], iv[2], iv[3], iv[4], iv[5]);
            Note("    +28 /1024: %.3f %.3f %.3f | %.3f %.3f %.3f",
                 a8f(iv[0]), a8f(iv[1]), a8f(iv[2]), a8f(iv[3]), a8f(iv[4]), a8f(iv[5]));
        }

        /* (c) kameraya uzaklik: +3DC blogundaki float x,y,z kullanilir
           (log'da bu blogun entity konumu oldugu goruldu) */
        float p6[6];
        bool pOk = sread((const void*)(uintptr_t)(e + 0x3DC), p6, sizeof(p6));
        if (camOk && pOk) {
            float dx = p6[0] - camx, dy = p6[1] - camy, dz = p6[2] - camz;
            float d = sqrtf(dx * dx + dy * dy + dz * dz);
            Note("    uzaklik: %.2f birim%s", d, (d < 30.0f) ? "  <= KENDI (30 birim)" : "");
        }

        /* (d) +3DC aday blogu (ham float) */
        if (pOk)
            Note("    +3DC f: %8.3f %8.3f %8.3f | %8.3f %8.3f %8.3f",
                 p6[0], p6[1], p6[2], p6[3], p6[4], p6[5]);

        /* (e) YOGUN DUMP: +0x40..+0xFC, 4 bayt adimla = 48 dword, TEK satir.
           Neden 4 nokta yetmiyor: skill[20] tek basina 80 bayt ve bitisik;
           +40/+60/+80/+A0 aradaki slotlari kaciriyor. Header (atypes.h) yok ->
           bu yogun dump + iki gecisli diff tek yol. 12 entity'ye kadar. */
        if (i < 12) {
            int32_t raw48[48];
            if (sread((const void*)(uintptr_t)(e + 0x40), raw48, sizeof(raw48))) {
                char line[900];
                int off = snprintf(line, sizeof(line), "    D%d %08X +40..FC:", i, e);
                for (int k = 0; k < 48 && off < (int)sizeof(line) - 16; k++)
                    off += snprintf(line + off, sizeof(line) - off, " %d", raw48[k]);
                NoteBig("%s", line);
            }
        }

        if (sread((const void*)(uintptr_t)e, raw, 64)) {
            hex32(raw, hx, 32);    Note("    hx00: %s", hx);
            hex32(raw + 32, hx, 32); Note("    hx20: %s", hx);
        }
        cnt++;
        if (!nxt || nxt == e) break;
        e = nxt;
    }
    Note("[acknex] tarama bitti: %d node", cnt);
}

static DWORD WINAPI worker(LPVOID)
{
    /* Faz anahtari (kontrol testi): C:\zula\phase.txt
       0 = DllMain'de thread YOK (DllMain kontrol eder)
       1 = bos thread: hicbir kod calismaz, sadece uyur
       2 = + MH_Initialize tek basina
       3 = + init_dx9 (Direct3DCreate9 hook + kopya vtable)
       4 = KADEME 1: sadece LoadLibraryA("d3d11.dll") + log
       5 = KADEME 3 on testi: DX9 hook kur + yakalama bekle
       7 = erken asama + zararsiz modul (LoadLibrary version.dll)
       Okunamazsa 3. */
    /* phase.txt artik ESP katman kapisi (esp_e15.cpp): 3..7. Eski
       crash-test dallari devre disi; worker normal akisla baslar. */
    int phase = 3;

    /* Faz 1: hicbir sey yapma. STL/CRT/dosya EKSIK - suclu thread'in
       kendisi mi yoksa ilk islemleri mi, diye ayristirir. Log da ham
       WriteFile (STL yok). */
    if (phase == 1) {
        {
            HANDLE h = CreateFileA("C:\\zula\\cheat.log", FILE_APPEND_DATA,
                                   FILE_SHARE_WRITE | FILE_SHARE_READ, NULL,
                                   OPEN_ALWAYS, 0, NULL);
            if (h != INVALID_HANDLE_VALUE) {
                DWORD w = 0;
                const char* m = "[faz1] worker thread calisiyor, simdi uyuyacak\r\n";
                WriteFile(h, m, (DWORD)strlen(m), &w, NULL);
                CloseHandle(h);
            }
        }
        for (;;) Sleep(1000);
    }

    Note("[*] worker: basladi (faz=%d)", phase);

    /* --- KADEME 1 (faz 4): yeni modul sokma testi.
       d3d9.dll zaten yuklu (oyun DX9) - LoadLibrary sadece refcount artirir,
       BE'nin tepkisini olcmez. Anlamli olan d3d11.dll: ilk kez modul girer. */
    if (phase == 4) {
        Note("[k1] LoadLibraryA(d3d11.dll) cagiriliyor");
        HMODULE h = LoadLibraryA("d3d11.dll");
        if (h) Note("[k1] d3d11.dll YUKLENDI base=%p", (void*)h);
        else   Note("[k1] d3d11.dll yuklenemedi hata=%lu", GetLastError());
        Note("[k1] kademe 1 tamam, 60 sn yasiyor mu");
        while (!g_unload) Sleep(500);
        cleanup();
        return 0;
    }

    /* --- KADEME 1b (faz 6): AYRISTIRMA.
       Zararsiz, muhtemelen yuklu olmayan yeni bir modul.
       Yasarsa  -> suclu d3d11'e BEZER bir sey (d3d11'e ozel tepki).
       Olurse   -> suclu PROCESS'E HER YENI MODUL GIRISI (d3d11 ozel degil). */
    if (phase == 6) {
        Note("[k1b] onceki modul sayisi biliniyor, LoadLibraryA(version.dll)");
        HMODULE h = LoadLibraryA("version.dll");
        if (h) Note("[k1b] version.dll YUKLENDI base=%p", (void*)h);
        else   Note("[k1b] version.dll yuklenemedi hata=%lu", GetLastError());
        Note("[k1b] kademe 1b tamam, 60 sn yasiyor mu");
        while (!g_unload) Sleep(500);
        cleanup();
        return 0;
    }

    /* --- KADEME 1c (faz 7): ERKEN ASAMA + zararsiz modul.
       faz 6 olgun asamada (160 modul) yasadi. Bu test ERKEN asamada
       (d3d9/d3d11 henuz yokken) LoadLibrary olcer:
       Yasarsa  -> erken enjeksiyon + yeni modul guvenli, DX9 hook erken
                   asamada kurulabilir (d3d9 daha yokken yakalanir).
       Olurse   -> erken asama + LoadLibrary yasak; DX9 hook gec asamada
                   Direct3DCreate9 cagrisini kacirir, alternatif gerekir. */
    if (phase == 7) {
        Note("[k1c] ERKEN asama testi: LoadLibraryA(version.dll)");
        HMODULE h = LoadLibraryA("version.dll");
        if (h) Note("[k1c] version.dll YUKLENDI base=%p", (void*)h);
        else   Note("[k1c] version.dll yuklenemedi hata=%lu", GetLastError());
        Note("[k1c] kademe 1c tamam, 60 sn yasiyor mu");
        while (!g_unload) Sleep(500);
        cleanup();
        return 0;
    }

    cfg_load();

    /* acknexVer: erken surum denetimi (read-only karari ESP yazimini kapatir) */
    {
        HMODULE hmv = GetModuleHandleA("acknex.dll");
        if (hmv) acknex_ver_once((uint8_t*)hmv);
    }

    if (phase >= 2) {
        MH_STATUS s = MH_Initialize();
        /* Ilk sonraki cagri MH_ERROR_ALREADY_INITIALIZED dondurur;
           != MH_OK ile sonsuz dongu olusuyordu. */
        if (s != MH_OK && s != MH_ERROR_ALREADY_INITIALIZED) {
            Note("[-] worker: MH_Initialize hatasi=%d, 200 ms sonra tekrar", (int)s);
            while (!g_unload) {
                Sleep(200);
                s = MH_Initialize();
                if (s == MH_OK || s == MH_ERROR_ALREADY_INITIALIZED) break;
            }
        }
        Note("[*] worker: MinHook OK (durum=%d)", (int)s);
        dinol_kur();   /* FAZ A: DI dummy-device .text yamasi (gec enjeksiyonda da calisir) */
    }

    if (phase == 5) {
        /* KADEME 3 on testi: DX9 hook yalnizca kurulur, oyunun
           Direct3DCreate9/CreateDevice cagrisi beklenir (yakalama testi). */
        Note("[dx9] faz=5: hook kuruluyor, yakalama beklenecek");
        if (init_dx9()) Note("[dx9] hook kuruldu - oyun cagrisi bekleniyor (60 sn)");
        else             Note("[dx9] hook KURULAMADI");
        while (!g_unload) Sleep(500);
        cleanup();
        return 0;
    }

    if (phase >= 3) {
        if (init_dx9()) {
            Note("[+] worker: init_dx9 bitti (hook aktif)");
        } else {
            Note("[!] worker: init_dx9 basarisiz (faz=%d)", phase);
        }
    }

    if (phase < 3) {
        /* Kontrol fazlari: sadece yasiyor mu diye bekle */
        while (!g_unload) Sleep(500);
        cleanup();
        return 0;
    }

    /* --- CTL halkasi: loader <-> menu baglantisi (100 ms) ---
       Loader kapaliysa mapping yok -> menu LOADER YOK bandi ile calisir. */
    {
        HANDLE hc = CreateThread(nullptr, 0, ctl_thread, nullptr, 0, nullptr);
        Note("[ctl] halka thread %s", hc ? "aktif" : "OLUSTURULAMADI");
        if (hc) CloseHandle(hc);
    }

    /* --- pd3ddev izleme thread'i (FAZ 0) ---
       2 sn'de bir ENGINE_VARS + 0xA9C (pd3ddev) okur.
       Cihaz bulununca hook_device() bir kez cagirilir.
       g_devHooked bayrak -> ikinci deneme yok. */
    {
        struct PdThread {
            static DWORD WINAPI run(LPVOID) {
                Note("[pd3d] izleme thread basladi (2 sn aralik)");
                for (;;) {
                    Sleep(2000);
                    if (g_unload) break;
                    if (g_devHooked) { Sleep(5000); continue; }

                    HMODULE hm = GetModuleHandleA("acknex.dll");
                    if (!hm) {
                        Note("[pd3d] acknex.dll henuz yuklu degil");
                        continue;
                    }
                    uintptr_t ev  = (uintptr_t)hm + 0x251770;      /* ENGINE_VARS */
                    uintptr_t dev = *(volatile uintptr_t*)(ev + 0xA9C); /* pd3ddev */
                    if (!dev) {
                        Note("[pd3d] pd3ddev=NULL (EV=0x%p+0xA9C)", (void*)ev);
                        continue;
                    }
                    Note("[pd3d] pd3ddev=0x%p -> hook_device cagriliyor", (void*)dev);
                    hook_device((IDirect3DDevice9*)dev);
                    if (g_devHooked)
                        Note("[pd3d] FAZ 0 KAPI: hook tamam (pd3ddev yolu)");
                    else
                        Note("[pd3d] hook_device basarisiz - 2 sn sonra tekrar");
                }
                return 0;
            }
        };
        HANDLE ht = CreateThread(nullptr, 0, PdThread::run, nullptr, 0, nullptr);
        Note("[pd3d] izleme thread %s", ht ? "aktif" : "OLUSTURULAMADI");
        if (ht) CloseHandle(ht);
    }

    Note("[*] worker: DX9 hook hazir, il2 bekleme basladi");

    /* Enjeksiyon SONRASI BIR KEZ: il2_init -> resolve -> g_ready.
       resolve() tick'ten CAGRILMAZ (spec): sadece burada bir kez +
       menudeki "Yeniden coz" butonu.
       Bekleme YOK: tek seferlik acknex/GameAssembly kontrolu. */
    {
        bool il2ok = il2_init();

        std::lock_guard<std::mutex> lk(g_pm);
        resolve();                       /* stub: offset seti (g_off) */
        ctl_log_anchor("init");          /* Kapi 3: cheat.log anchor satiri */
        g_ready = true;                  /* menu + tick akisi acilir */
        Note(il2ok ? "[+] il2_init OK, resolve bitti, g_ready=1"
                   : "[!] il2_init atlandi, g_ready=1 (sadece menu)");
    }

    /* Asama 2: bir kez zorla tara, sonrasinda liste degisince tekrar tarar
       (oyun ana menudeyken liste bos olur -> mac icinde kendiliginden loglanir). */
    acknex_scan(true);

    /* BBOX katmani: export'ler enjeksiyon sonrasi BIR KEZ cozulur
       (tick'ten hic cagrilmaz); basarisizsa log + e15 kendi kutusu kalir. */
    esp_resolve_exports();

    {
        int t = 0, c = 0;
        while (!g_unload) {
            if (!g_ready) { std::lock_guard<std::mutex> lk(g_pm); }
            Sleep(100);
            if (++t >= 100) { t = 0; acknex_scan(false); }   /* 10 sn'de bir liste */
            if (++c >= 10) {                                 /* 1 sn'de bir kamera */
                c = 0;
                HMODULE hm = GetModuleHandleA("acknex.dll");
                if (hm)
                    cam_dump(rd32((const void*)((uint8_t*)hm + 0x252088)), false);
            }
        }
    }

    cleanup();
    return 0;
}

/* Teşhis: manuel map RtlCreateUserThread ile çağrılıyor, RDX (reason)
   güvensiz - ilk çağrıda ne geldiğini ham log'a yaz. */
static void dmain_note(HMODULE mod, DWORD reason)
{
    HANDLE h = CreateFileA("C:\\zula\\cheat.log", FILE_APPEND_DATA,
                           FILE_SHARE_WRITE | FILE_SHARE_READ, NULL,
                           OPEN_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    char b[96];
    int n = wsprintfA(b, "[DllMain] mod=%p reason=%lu\r\n", (void*)mod, (unsigned long)reason);
    DWORD w = 0;
    if (n > 0) WriteFile(h, b, (DWORD)n, &w, NULL);
    CloseHandle(h);
}

/* Manuel map: RtlCreateUserThread StartAddress'i tek argumanla cagirir
   (RCX=Base); RDX'teki reason DLL_PROCESS_ATTACH degildir. CRT'nin
   varsayilan girişi (_DllMainCRTStartup) DllMain'i kendi reason'uyla
   cagirir; FAZ -1'de entry'den CIKARILDI. Yerine _CRT_INIT (CRT'yi
   baslatir, DllMain'i cagirmaz) + acik DllMain(ATTACH) cagrisi kullanilir;
   boylece reason sabitlenir ve CRT iki kez baslatilmaz. */
extern "C" BOOL WINAPI _CRT_INIT(HMODULE, DWORD, LPVOID);
BOOL APIENTRY DllMain(HMODULE, DWORD, LPVOID);   /* asagida tanimli - entry'den once bildirim */

extern "C" BOOL WINAPI zula_entry(void* base)
{
    /* Manuel map'te parametre gecersiz gelebilir: WOW64 thread baslangicinda
       [esp+4] yanlis deger (donus adresinin ust yarisi) tasima riski var.
       Modul tabani koddan kendiliginden bulunur - VirtualQuery'nin
       AllocationBase'i image'in tam baslangicidir. */
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery((const void*)&zula_entry, &mbi, sizeof(mbi)) && mbi.AllocationBase)
        base = mbi.AllocationBase;
    g_d05DllBase = (uintptr_t)base;

    dmain_note((HMODULE)base, 0xDEADu);   // teşhis: entry calisti
    _CRT_INIT((HMODULE)base, DLL_PROCESS_ATTACH, NULL);
    BOOL ok = DllMain((HMODULE)base, DLL_PROCESS_ATTACH, NULL);
    /* CRT init sonrasi: Note artik guvenli */
    Note("[cheat] entry mod=%p ok=%d", base, (int)ok);
    return ok;
}

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID)
{
    static volatile LONG g_started = 0;

    dmain_note(mod, reason);

    /* Manuel map: RtlCreateUserThread StartAddress'i tek argumanla cagirir
       (RCX=Base); RDX'deki reason degismez bellekten gelir, DLL_PROCESS_ATTACH
       olmayabilir. Ilk cagri her ne olursa olsun worker baslatilir;
       DETACH yalnizca worker zaten baslamissa unload sayilir. */
    if (reason == DLL_PROCESS_DETACH && InterlockedCompareExchange(&g_started, 0, 0) != 0) {
        g_unload = true;
        esp_e15_restore_all();             /* senkron restore (unload) */
        if (g_workerThread) {
            WaitForSingleObject(g_workerThread, 1500);
        }
        Sleep(150);
        return TRUE;
    }

    if (InterlockedCompareExchange(&g_started, 1, 0) == 0) {
        /* Faz 0 (kontrol testi): sadece DllMain, thread YOK.
           Faz 0 yasar ama 1 olurse -> suclu worker thread'i.
           Faz 0 da olurse -> suclu DLL'in kendisi (map/CRT/global ctor). */
        int phase = 3;
        if (phase == 0) {
            dmain_note(mod, 0xF00Du);   /* faz=0: thread olusturulmedi */
            return TRUE;
        }
        dmain_note(mod, 0xF00Eu);       /* faz>=1: thread olusturulacak */
        DisableThreadLibraryCalls(mod);
        g_workerThread = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
    }
    return TRUE;
}