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

/* Kapi 3 kaniti: cheat.log'a acknex_base + viewAnchor (RVA 0x243E90
   = camera EV+0x918). worker resolve sonrasi + RESCAN'de cagrilir. */
static void ctl_log_anchor(const char* tag)
{
    HMODULE hm = GetModuleHandleA("acknex.dll");
    uint64_t b = hm ? (uint64_t)(uintptr_t)hm : 0;
    Note("[%s] acknex_base=0x%llX viewAnchor=0x%llX", tag,
         (unsigned long long)b, (unsigned long long)(b + 0x243E90));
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
static void tick();
void cfg_load();
void cfg_save();

/* README ile ayni yol: C:\zula\cheat.ini (metin, key=value)
   Daha once goreli "zula.cfg" + binary dump idi - README ile uyusmuyordu. */
static const char* CFG_PATH = "C:\\zula\\cheat.ini";

void cfg_save()
{
    std::ofstream f(CFG_PATH, std::ios::trunc);
    if (!f) return;
    f << "esp="      << (cfg.esp      ? 1 : 0) << "\n"
      << "teamOnly=" << (cfg.teamOnly ? 1 : 0) << "\n"
      << "aim="      << (cfg.aim      ? 1 : 0) << "\n"
      << "noRecoil=" << (cfg.noRecoil ? 1 : 0) << "\n"
      << "ammo="     << (cfg.ammo     ? 1 : 0) << "\n"
      << "speed="    << (cfg.speed    ? 1 : 0) << "\n"
      << "key="      << cfg.key      << "\n"
      << "fov="      << cfg.fov      << "\n"
      << "speedVal=" << cfg.speedVal << "\n"
      /* Gorsel */
      << "box="      << (cfg.box      ? 1 : 0) << "\n"
      << "nm="       << (cfg.nm       ? 1 : 0) << "\n"
      << "dist="     << (cfg.dist     ? 1 : 0) << "\n"
      << "hpBar="    << (cfg.hpBar    ? 1 : 0) << "\n"
      << "teamColor="<< (cfg.teamColor? 1 : 0)<< "\n"
      << "snapline=" << (cfg.snapline ? 1 : 0) << "\n"
      << "headDot="  << (cfg.headDot  ? 1 : 0) << "\n"
      << "espKey="   << (cfg.espKey   ? 1 : 0) << "\n"
      << "espDist="  << cfg.espDist   << "\n"
      << "circle="   << (cfg.circle   ? 1 : 0) << "\n"
      << "circleFov="<< cfg.circleFov << "\n"
      << "fillA="    << cfg.fillA     << "\n"
      /* Nisan */
      << "aimSmooth="<< (cfg.aimSmooth? 1 : 0) << "\n"
      << "aimHead="  << (cfg.aimHead  ? 1 : 0) << "\n"
      << "aimTeam="  << (cfg.aimTeam  ? 1 : 0) << "\n"
      << "aimHold="  << (cfg.aimHold  ? 1 : 0) << "\n"
      << "aimTarget="<< cfg.aimTarget << "\n"
      << "aimKey="   << cfg.aimKey    << "\n"
      << "aimRange=" << cfg.aimRange  << "\n"
      << "aimTilt="  << cfg.aimTilt   << "\n"
      /* Oyuncu */
      << "hpLock="   << (cfg.hpLock   ? 1 : 0) << "\n"
      << "posMem="   << (cfg.posMem   ? 1 : 0) << "\n"
      << "posX="     << cfg.posX << "\n"
      << "posY="     << cfg.posY << "\n"
      << "posZ="     << cfg.posZ << "\n"
      /* Sistem */
      << "menuKey="  << cfg.menuKey   << "\n"
      /* wmOn (watermark) kaldirildi: UI v1'de watermark yok */
      << "theme="    << cfg.theme     << "\n"
      << "mx="       << cfg.mx        << "\n"
      << "my="       << cfg.my        << "\n";
}

void cfg_load()
{
    std::ifstream f(CFG_PATH);
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        std::istringstream is(v);
        int t = 0;
        /* bool anahtarlar: tamlama == 1 olan her sey bool olarak okunur */
        if      (k == "esp")       { is >> t; cfg.esp = (t != 0); }
        else if (k == "teamOnly")  { is >> t; cfg.teamOnly = (t != 0); }
        else if (k == "aim")       { is >> t; cfg.aim = (t != 0); }
        else if (k == "noRecoil")  { is >> t; cfg.noRecoil = (t != 0); }
        else if (k == "ammo")      { is >> t; cfg.ammo = (t != 0); }
        else if (k == "speed")     { is >> t; cfg.speed = (t != 0); }
        else if (k == "box")       { is >> t; cfg.box = (t != 0); }
        else if (k == "nm")        { is >> t; cfg.nm = (t != 0); }
        else if (k == "dist")      { is >> t; cfg.dist = (t != 0); }
        else if (k == "hpBar")     { is >> t; cfg.hpBar = (t != 0); }
        else if (k == "teamColor") { is >> t; cfg.teamColor = (t != 0); }
        else if (k == "snapline")  { is >> t; cfg.snapline = (t != 0); }
        else if (k == "headDot")   { is >> t; cfg.headDot = (t != 0); }
        else if (k == "espKey")    { is >> t; cfg.espKey = (t != 0); }
        else if (k == "circle")    { is >> t; cfg.circle = (t != 0); }
        else if (k == "aimSmooth") { is >> t; cfg.aimSmooth = (t != 0); }
        else if (k == "aimHead")   { is >> t; cfg.aimHead = (t != 0); }
        else if (k == "aimTeam")   { is >> t; cfg.aimTeam = (t != 0); }
        else if (k == "aimHold")   { is >> t; cfg.aimHold = (t != 0); }
        else if (k == "hpLock")    { is >> t; cfg.hpLock = (t != 0); }
        else if (k == "posMem")    { is >> t; cfg.posMem = (t != 0); }
        /* wmOn yok sayilir (eski cfg uyumu - alan silindi) */
        /* sayisal anahtarlar */
        else if (k == "key")       { is >> cfg.key; }
        else if (k == "fov")       { is >> cfg.fov; }
        else if (k == "speedVal")  { is >> cfg.speedVal; }
        else if (k == "espDist")   { is >> cfg.espDist; }
        else if (k == "circleFov") { is >> cfg.circleFov; }
        else if (k == "fillA")     { is >> cfg.fillA; }
        else if (k == "aimTarget") { is >> cfg.aimTarget; }
        else if (k == "aimKey")    { is >> cfg.aimKey; }
        else if (k == "aimRange")  { is >> cfg.aimRange; }
        else if (k == "aimTilt")   { is >> cfg.aimTilt; }
        else if (k == "posX")      { is >> cfg.posX; }
        else if (k == "posY")      { is >> cfg.posY; }
        else if (k == "posZ")      { is >> cfg.posZ; }
        else if (k == "menuKey")   { is >> cfg.menuKey; }
        else if (k == "theme")     { is >> cfg.theme; }
        else if (k == "mx")        { is >> cfg.mx; }
        else if (k == "my")        { is >> cfg.my; }
    }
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
    if (!g_ready || !g_local || !GetAsyncKeyState(cfg.key)) return;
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
    if (g_ready) esp();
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
     ENGINE_VARS = acknex_base + 0x243578 (0xAF4 bayt, .data, statik)
     camera EV+0x918 (RVA 0x243E90) / me EV+0x928 / you EV+0x92C / player EV+0x9B4
     matView EV+0xA04 (RVA 0x243F7C) / matProj EV+0xA0C (RVA 0x243F84)
     liste basi = acknex_base + 0x265E6C (ENGINE_VARS DISINDA)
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
    uint32_t head = rd32(base + 0x265E6C);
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

    uint32_t matVptr = rd32(base + 0x243F7C); /* matView ptr */
    uint32_t matPptr = rd32(base + 0x243F84); /* matProj ptr */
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
            uint32_t mePtr  = rd32(base + 0x243978 + 0x928);
            uint32_t camPtr = rd32(base + 0x243978 + 0x918);
            if (d5b_frame < 5) { d5b_mePtr[d5b_frame]=mePtr; d5b_camPtr[d5b_frame]=camPtr; d5b_frame++; }
            if (d5b_frame >= 5 && !d5b_ready) d5b_ready = true;

            if (d5b_ready) {
                /* ENGINE_VARS+0x910..0x930 (32B = 8 DWORD) hexdump */
                char engv[256]; engv[0]=0;
                __try {
                    uint32_t dv[8]={};
                    for(int i=0;i<8;i++) dv[i]=rd32(base + 0x243978 + 0x910 + i*4);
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
    if (g_d05cLogged) return;
    if (!g_c2done) return;
    const char* B = g_d05Build[0] ? g_d05Build : "?";
    uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
    if (!base) return;

    /* --- ayni karede tum okumalar --- */
    uint32_t matVptr = rd32(base + 0x243F7C);
    uint32_t matPptr = rd32(base + 0x243F84);
    Mat4 V={}, P={};
    bool vOk = mat4_read(matVptr, V);
    bool pOk = mat4_read(matPptr, P);
    if (!vOk || !pOk) return;
    D3DVIEWPORT9 vp={}; bool vpOk=false;
    if (g_dev9) { __try { vpOk = SUCCEEDED(g_dev9->GetViewport(&vp)); } __except(EXCEPTION_EXECUTE_HANDLER) { vpOk=false; } }
    if (!vpOk || vp.Width==0 || vp.Height==0) return;

    /* kamera adaylari */
    float camA[3]; cam_from_view_row(V, camA);
    float camB[3]; cam_from_view_col(V, camB);
    float camT[3] = { V.m[12], V.m[13], V.m[14] }; /* 3. satir (translation row) */

    /* ref pozisyonu: D05b secimi -> me/cam entity */
    bool refOk = false; float ref[3]={0,0,0}; const char* refName="none";
    if (g_d05_meRefOk) { ref[0]=g_d05_meRef[0]; ref[1]=g_d05_meRef[1]; ref[2]=g_d05_meRef[2]; refOk=true; refName="me"; }
    else if (g_d05_camRefOk) { ref[0]=g_d05_camRef[0]; ref[1]=g_d05_camRef[1]; ref[2]=g_d05_camRef[2]; refOk=true; refName="cam"; }
    else {
        /* fallback: D0 ile ayni okuma */
        uint32_t meEnt  = rd32(base + 0x243EA0);
        uint32_t camEnt = rd32(base + 0x243E90);
        auto readPos = [&](uint32_t ent, float out[3])->bool{
            if(!ent) return false;
            float a[3]={rdflt((uint8_t*)(uintptr_t)ent+0x3DC), rdflt((uint8_t*)(uintptr_t)ent+0x3E0), rdflt((uint8_t*)(uintptr_t)ent+0x3E4)};
            bool aOk = is_finite_f(a[0])&&is_finite_f(a[1])&&is_finite_f(a[2]) && fabsf(a[0])<100000.f && fabsf(a[1])<100000.f && fabsf(a[2])<100000.f && (fabsf(a[0])+fabsf(a[1])+fabsf(a[2]) > 1.0f);
            if(aOk){ out[0]=a[0]; out[1]=a[1]; out[2]=a[2]; return true; }
            int32_t ix=0,iy=0,iz=0; sread((uint8_t*)(uintptr_t)ent+0x28,&ix,4); sread((uint8_t*)(uintptr_t)ent+0x2C,&iy,4); sread((uint8_t*)(uintptr_t)ent+0x30,&iz,4);
            float b[3]={ (float)ix/1024.f, (float)iy/1024.f, (float)iz/1024.f };
            bool bOk = is_finite_f(b[0])&&is_finite_f(b[1])&&is_finite_f(b[2]) && fabsf(b[0])<100000.f && fabsf(b[1])<100000.f && fabsf(b[2])<100000.f && (fabsf(b[0])+fabsf(b[1])+fabsf(b[2]) > 1.0f);
            if(bOk){ out[0]=b[0]; out[1]=b[1]; out[2]=b[2]; return true; }
            return false;
        };
        float me[3]={0,0,0}, camE[3]={0,0,0};
        bool meOk=readPos(meEnt,me); bool camEOk=readPos(camEnt,camE);
        if(meOk){ ref[0]=me[0];ref[1]=me[1];ref[2]=me[2]; refOk=true; refName="me(ent)"; }
        else if(camEOk){ ref[0]=camE[0];ref[1]=camE[1];ref[2]=camE[2]; refOk=true; refName="cam(ent)"; }
    }

    auto dist3 = [&](float ax,float ay,float az, float bx,float by,float bz)->float{ float dx=ax-bx,dy=ay-by,dz=az-bz; return sqrtf(dx*dx+dy*dy+dz*dz); };
    float errA = refOk ? dist3(camA[0],camA[1],camA[2], ref[0],ref[1],ref[2]) : 99999.f;
    float errB = refOk ? dist3(camB[0],camB[1],camB[2], ref[0],ref[1],ref[2]) : 99999.f;
    float errT = refOk ? dist3(camT[0],camT[1],camT[2], ref[0],ref[1],ref[2]) : 99999.f;

    bool rowOk = layout_row_ok(V);
    bool colOk = layout_col_ok(V);
    int layoutIdx = 0;
    if (refOk && errB < errA) layoutIdx = 1;
    const char* layoutName = (layoutIdx==0)?"row":"col";

    float fwdR[3] = { V.m[2], V.m[6], V.m[10] };
    float fwdC[3] = { V.m[8], V.m[9], V.m[10] };
    float* fwdM = (layoutIdx==0)?fwdR:fwdC;

    uint32_t viewAnchor = rd32(base + 0x271E6C);
    float pan=0.f, tilt=0.f; bool panOk=false;
    if (viewAnchor) {
        int32_t panI=0, tiltI=0;
        __try { sread((uint8_t*)(uintptr_t)viewAnchor+0x34,&panI,4); sread((uint8_t*)(uintptr_t)viewAnchor+0x38,&tiltI,4); panOk=true; } __except(EXCEPTION_EXECUTE_HANDLER){ panOk=false; }
        pan = (float)panI / 1024.f; tilt = (float)tiltI / 1024.f;
    }
    const float D2R = 0.0174532925f;
    float pr = pan*D2R, tr = tilt*D2R;
    float fwdPT[3] = { sinf(pr)*cosf(tr), cosf(pr)*cosf(tr), -sinf(tr) };
    float angPT_M = d05_ang(fwdPT[0],fwdPT[1],fwdPT[2], fwdM[0],fwdM[1],fwdM[2]);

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

    struct Stat { float avgRatio; float dev; float minDist; int n; bool passA; bool passC; float minRatio; float maxRatio; };
    auto evalCam = [&](float cx,float cy,float cz, bool row)->Stat{
        Stat s{}; s.avgRatio=0; s.dev=0; s.minDist=999999.f; s.n=0; s.passA=false; s.passC=false; s.minRatio=999999.f; s.maxRatio=-999999.f;
        float sum=0, sum2=0; int n=0;
        for(int i=0;i<g_candN && i<64;i++){
            FazcCand& c = g_cands[i];
            float dx=c.tx-cx, dy=c.ty-cy, dz=c.tz-cz;
            float dist = sqrtf(dx*dx+dy*dy+dz*dz);
            if(!(dist>0.01f) || !is_finite_f(dist)) continue;
            if(dist < s.minDist) s.minDist = dist;
            float sx=0,sy=0,w=0;
            bool on = project(c.tx,c.ty,c.tz, row, sx,sy,w);
            if(!on) continue;
            float ratio = dist / w;
            if(!is_finite_f(ratio)) continue;
            sum += ratio; sum2 += ratio*ratio; n++;
            if(ratio < s.minRatio) s.minRatio = ratio;
            if(ratio > s.maxRatio) s.maxRatio = ratio;
        }
        s.n=n;
        if(n>0){ s.avgRatio = sum/n; float var = (sum2/n) - (s.avgRatio*s.avgRatio); s.dev = (var>0)?sqrtf(var):0.f; }
        s.passA = (n>0 && s.avgRatio>=0.8f && s.avgRatio<=1.25f);
        s.passC = (s.minDist < 300.f);
        return s;
    };

    Stat SA = evalCam(camA[0],camA[1],camA[2], true);
    Stat SB = evalCam(camA[0],camA[1],camA[2], false);
    Stat STrow = evalCam(camT[0],camT[1],camT[2], true);
    Stat STcol = evalCam(camT[0],camT[1],camT[2], false);

    int nearIdx = -1; float nearDist=999999.f; float nearDir[3]={0,0,0};
    for(int i=0;i<g_candN && i<64;i++){
        FazcCand& c=g_cands[i];
        float dx=c.tx-camA[0], dy=c.ty-camA[1], dz=c.tz-camA[2];
        float d=sqrtf(dx*dx+dy*dy+dz*dz);
        if(d>0.01f && d<nearDist){ nearDist=d; nearIdx=i; nearDir[0]=dx/d; nearDir[1]=dy/d; nearDir[2]=dz/d; }
    }
    float angPT_N = (nearIdx>=0) ? d05_ang(fwdPT[0],fwdPT[1],fwdPT[2], nearDir[0],nearDir[1],nearDir[2]) : 9999.f;
    float angM_N  = (nearIdx>=0) ? d05_ang(fwdM[0],fwdM[1],fwdM[2],  nearDir[0],nearDir[1],nearDir[2]) : 9999.f;

    bool passA = SA.passA;
    bool passB = (angPT_M < 5.0f);
    bool passC = SA.passC;
    bool passA_D = STrow.passA || STcol.passA;
    bool passC_D = STrow.passC || STcol.passC;
    const char* dNote = "yok";
    const char* secilen = "camA(row)";
    if (passA && passC) { secilen = "camA(row)"; dNote="camA_ok"; }
    else if ((!passA || !passC) && (passA_D && passC_D)) { secilen = "t(row3)"; dNote="t_gecti(matris_cam->world_olabilir)"; }
    else if (passA || passB || passC) { secilen = "camA(row)-kismi"; dNote="kismi"; }
    else { secilen = "belirsiz"; dNote="henuz_yok"; }

    Note("[D05c][build %s] ref=%s ok=%d refPos=(%.1f,%.1f,%.1f)", B, refName, (int)refOk, ref[0],ref[1],ref[2]);
    Note("[D05c][build %s] camA(row)=(%.1f,%.1f,%.1f) errA=%.1f camB(col)=(%.1f,%.1f,%.1f) errB=%.1f camT(row3)=(%.1f,%.1f,%.1f) errT=%.1f",
         B, camA[0],camA[1],camA[2], errA, camB[0],camB[1],camB[2], errB, camT[0],camT[1],camT[2], errT);
    Note("[D05c][build %s] layout=%s rowOk=%d colOk=%d", B, layoutName, (int)rowOk, (int)colOk);
    Note("[D05c][build %s] panTilt=(%.2f,%.2f)deg panOk=%d fwdPT=(%.3f,%.3f,%.3f) fwdM=(%.3f,%.3f,%.3f) ang(PT,M)=%.2fdeg",
         B, pan, tilt, (int)panOk, fwdPT[0],fwdPT[1],fwdPT[2], fwdM[0],fwdM[1],fwdM[2], angPT_M);
    Note("[D05c][build %s] nearest=%d dist=%.1f dir=(%.3f,%.3f,%.3f) ang(PT,N)=%.2fdeg ang(M,N)=%.2fdeg",
         B, nearIdx, nearDist, nearDir[0],nearDir[1],nearDir[2], angPT_N, angM_N);
    Note("[D05c][build %s] A(camA,row): n=%d avgRatio=%.3f dev=%.3f minR=%.3f maxR=%.3f minDist=%.1f passA=%d passC=%d",
         B, SA.n, SA.avgRatio, SA.dev, SA.minRatio, SA.maxRatio, SA.minDist, (int)SA.passA, (int)SA.passC);
    Note("[D05c][build %s] A(camA,col): n=%d avgRatio=%.3f dev=%.3f minDist=%.1f passA=%d passC=%d",
         B, SB.n, SB.avgRatio, SB.dev, SB.minDist, (int)SB.passA, (int)SB.passC);
    Note("[D05c][build %s] D(camT=row3,row): n=%d avgRatio=%.3f dev=%.3f minDist=%.1f passA=%d passC=%d",
         B, STrow.n, STrow.avgRatio, STrow.dev, STrow.minDist, (int)STrow.passA, (int)STrow.passC);
    Note("[D05c][build %s] D(camT=row3,col): n=%d avgRatio=%.3f dev=%.3f minDist=%.1f passA=%d passC=%d",
         B, STcol.n, STcol.avgRatio, STcol.dev, STcol.minDist, (int)STcol.passA, (int)STcol.passC);

    char aStr[64], bStr[64], cStr[64], dStr[160];
    _snprintf_s(aStr,sizeof(aStr),_TRUNCATE,"%s(avgR=%.2f n=%d)", passA?"GECTI":"GECMEDI", SA.avgRatio, SA.n);
    _snprintf_s(bStr,sizeof(bStr),_TRUNCATE,"%s(angPT_M=%.2f)", passB?"GECTI":"GECMEDI", angPT_M);
    _snprintf_s(cStr,sizeof(cStr),_TRUNCATE,"%s(minDist=%.1f)", passC?"GECTI":"GECMEDI", SA.minDist);
    _snprintf_s(dStr,sizeof(dStr),_TRUNCATE,"%s(Trow avgR=%.2f n=%d minD=%.1f | Tcol avgR=%.2f n=%d minD=%.1f)", dNote, STrow.avgRatio, STrow.n, STrow.minDist, STcol.avgRatio, STcol.n, STcol.minDist);
    Note("[D05c] A=%s B=%s C=%s D=%s secilen_konum=%s(%.1f,%.1f,%.1f)", aStr, bStr, cStr, dStr, secilen, camA[0],camA[1],camA[2]);
    g_d05cLogged = true;
}


static void fazd_d0(void)
{
    if (g_d0done) return;
    if (!g_c2done) return; /* pos_src + adaylar hazir */

    uint8_t* base = (uint8_t*)GetModuleHandleA("acknex.dll");
    if (!base) return;

    uint32_t meEnt  = rd32(base + 0x243EA0); /* ENGINE_VARS+0x928 */
    uint32_t camEnt = rd32(base + 0x243E90); /* ENGINE_VARS+0x918 */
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


    uint32_t matVptr = rd32(base + 0x243F7C);
    uint32_t matPptr = rd32(base + 0x243F84);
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
    if (!g_open) return;
    fazb_resolve();
    if (!g_bResolved && !g_bResolveFail) return;
    fazc_c0();
    fazc_c1();
    fazc_c2();
    /* C3b manuel proj kaniti daha once alindi; D0 karar adimi */
    fazd_d0();
    fazd05c(); /* D0.5c: otelemeyi bagimsiz referanslarla kanitla */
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
    uint32_t viewAnchor = rd32(base + 0x271E6C);
    if (!viewAnchor) { Note("[B] view yok"); return; }

    g_bStep = 4;
    uint32_t head = rd32(base + 0x265E6C);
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

/* RVA stabilite denetimi: acknex_ver=<FileVersion>_<SizeOfImage>
   C:\zula\offsets.ini'ye yazilir; sonraki calistirmada UYUSMAZSA
   yuksek sesle patlar (tum offset'ler bu build'e ait, baska build'de yanlis). */
static bool acknex_ver_check(uint8_t* base)
{
    char ver[128] = "?";

    /* FileVersion: diskteki acknex.dll (C:\zula\Game) */
    {
        DWORD sz = GetFileVersionInfoSizeA("C:\\zula\\Game\\acknex.dll", NULL);
        if (sz) {
            std::vector<char> buf(sz);
            if (GetFileVersionInfoA("C:\\zula\\Game\\acknex.dll", 0, sz, buf.data())) {
                VS_FIXEDFILEINFO* fi = nullptr; UINT ln = 0;
                if (VerQueryValueA(buf.data(), "\\", (void**)&fi, &ln) && fi) {
                    wsprintfA(ver, "%u.%u.%u.%u",
                              (unsigned)(fi->dwFileVersionMS >> 16),
                              (unsigned)(fi->dwFileVersionMS & 0xFFFF),
                              (unsigned)(fi->dwFileVersionLS >> 16),
                              (unsigned)(fi->dwFileVersionLS & 0xFFFF));
                }
            }
        }
    }

    /* SizeOfImage: bellekteki PE basligindan (ASLR'den bagimsiz) */
    DWORD szimg = 0;
    {
        IMAGE_DOS_HEADER* dh = (IMAGE_DOS_HEADER*)base;
        if (dh->e_magic == IMAGE_DOS_SIGNATURE) {
            IMAGE_NT_HEADERS32* nt = (IMAGE_NT_HEADERS32*)(base + dh->e_lfanew);
            if (nt->Signature == IMAGE_NT_SIGNATURE)
                szimg = nt->OptionalHeader.SizeOfImage;
        }
    }

    char key[160];
    wsprintfA(key, "%s_%08X", ver, szimg);

    /* oku: varsa ve uyusmuyorsa PATLA */
    bool mismatch = false, have = false;
    {
        std::ifstream f("C:\\zula\\offsets.ini");
        std::string line;
        while (std::getline(f, line)) {
            if (line.rfind("acknex_ver=", 0) == 0) {
                have = true;
                if (line.substr(11) != key) mismatch = true;
                break;
            }
        }
    }
    if (mismatch) {
        Note("[!!!] ACKNEX SURUM UYUSMADI - offset'ler GECERSIZ");
        Note("[!!!] beklenen fark, yeni anahtar: %s", key);
        return false;                 /* tarama durdurulur */
    }
    if (!have) {
        std::ofstream f("C:\\zula\\offsets.ini", std::ios::app);
        if (f) f << "acknex_ver=" << key << "\n";
        Note("[+] acknex_ver kaydedildi: %s", key);
    } else {
        Note("[+] acknex_ver uyustu: %s", key);
    }
    return true;
}

static uint32_t g_ackHash = 0xFFFFFFFFu;
static DWORD    g_fullLast = 0;      /* full liste dump'i en az 30 sn'de bir */
static bool     g_ackVerOk = false;  /* surum denetimi bir kez yapilir */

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

    /* RVA stabilite: bir kez denetle, uyusmazsa tarama DURUR (patlar).
       BISICT1: ver_check ATLADI - 0x00000000/unknown kill penceresi
       (g_ready notu ile ASAMA 2 notu arasi). Test sonunda geri alinacak. */
    g_ackVerOk = true;

    uint32_t camera = rd32(base + 0x243E90);
    uint32_t me     = rd32(base + 0x243EA0);
    uint32_t you    = rd32(base + 0x243EA4);
    uint32_t player = rd32(base + 0x243F2C);
    uint32_t head   = rd32(base + 0x265E6C);
    uint32_t mn     = rd32(base + 0x265E70);
    uint32_t mx     = rd32(base + 0x265E74);

    /* AKTIF VIEW ANCHOR (kanit: [10271E6C] == AKTIF VIEW objesi):
       global = base + 0x271E6C, .data bolumunde.
       Tek kademe pointer: *(base+0x271E6C) dogrudan obje adresidir. */
    uint32_t avw   = rd32(base + 0x271E6C);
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
    uint32_t matV = rd32(base + 0x243F7C);
    uint32_t matP = rd32(base + 0x243F84);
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
        vws[1] = rd32(base + 0x243E94); vnm[1] = "light_view";
        vws[2] = rd32(base + 0x243E98); vnm[2] = "render_view";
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

    /* DERI BLOK YAPISI (byte-kayali kanit, 21:38 oturumu):
       D94..DC0 = 12 float: [?, aspect, FOV, 0.5, 0.5, x, y, z, pan, tilt, roll, ?]
       ornek: deri = 1.000 1.778 60.000 | 0.500 0.500 1464.849
                   + -471.502 44.327 88.896 | -3.170 0.000 718.500
       VIEW 3B1781B1 = 1464.849 -471.502 44.327 | 88.896 -3.170 0.000  FOV=60
       -> deri[5..10] = x,y,z,pan,tilt,roll ve deri[2] = FOV. BIREBIR. */
    deriOk = sread((const void*)(uintptr_t)(base + 0x271D94), deri, sizeof(deri));
    if (deriOk)
        Note("[acknex] deri D94..DC0: %.3f %.3f %.3f | %.3f %.3f %.3f",
             deri[0], deri[1], deri[2], deri[3], deri[4], deri[5]);
    if (deriOk)
        Note("                : %.3f %.3f %.3f | %.3f %.3f %.3f",
             deri[6], deri[7], deri[8], deri[9], deri[10], deri[11]);
    int32_t vp[4];
    if (sread((const void*)(uintptr_t)(base + 0x271D18), vp, sizeof(vp)))
        Note("[acknex] viewport D18..D24: %d %d %d %d", vp[0], vp[1], vp[2], vp[3]);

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
        uint32_t blk = rd32(base + 0x264748);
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
        for (int i = 0; i < 5; i++) {
            g[i] = rd32(base + 0x271E6C);
            if (i < 4) Sleep(20);
        }
        Note("[acknex] global poll: %08X %08X %08X %08X %08X",
             g[0], g[1], g[2], g[3], g[4]);
        bool flip = false;
        for (int i = 1; i < 5; i++) if (g[i] != g[0]) flip = true;
        if (flip) Note("[!!!] GLOBAL FLIP - 0x271E6C karede degisiyor");
        avw = g[2];                     /* ortadaki degeri anchor say */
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
        Note("[acknex] ANCHOR base+271E6C=%08X  hdr=%08X fl=%08X", avw, avwH, avwFl);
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
    int phase = 3;
    {
        std::ifstream pf("C:\\zula\\phase.txt");
        int v = 0;
        if (pf >> v && v >= 0 && v <= 7) phase = v;
    }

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
                    uintptr_t ev  = (uintptr_t)hm + 0x243578;      /* ENGINE_VARS */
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
                    cam_dump(rd32((const void*)((uint8_t*)hm + 0x243E90)), false);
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
        Sleep(300);
        return TRUE;
    }

    if (InterlockedCompareExchange(&g_started, 1, 0) == 0) {
        /* Faz 0 (kontrol testi): sadece DllMain, thread YOK.
           Faz 0 yasar ama 1 olurse -> suclu worker thread'i.
           Faz 0 da olurse -> suclu DLL'in kendisi (map/CRT/global ctor). */
        int phase = 3;
        {
            std::ifstream pf("C:\\zula\\phase.txt");
            int v = 0;
            if (pf >> v && v >= 0 && v <= 7) phase = v;
        }
        if (phase == 0) {
            dmain_note(mod, 0xF00Du);   /* faz=0: thread olusturulmedi */
            return TRUE;
        }
        dmain_note(mod, 0xF00Eu);       /* faz>=1: thread olusturulacak */
        DisableThreadLibraryCalls(mod);
        CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
    }
    return TRUE;
}
