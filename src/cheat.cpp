#include <Windows.h>
#include <d3d9.h>
#include <vector>
#include <string>
#include <map>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <ctime>
#include <cmath>
#include <mutex>
#include <cstdio>
#include <cstdint>
#include <algorithm>
#include <cstdlib>
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx9.h"
#include "MinHook.h"

/* Oyun renderer'i acknex.dll -> Direct3DCreate9 (DX9).
   d3d11/dxgi hic import edilmiyor; DX11 yolu tamamen silindi. */
#pragma comment(lib, "d3d9.lib")
#pragma comment(lib, "version.lib")   /* acknex_ver: FileVersion okumak icin */

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static HMODULE g_ga = nullptr;
/* g_open: hotkey thread YAZAR, render thread OKUR -> volatile.
   g_toggle: thread istegi (+1 ac, -1 kapat); user32 hook'lari (menu_open_side
   vs.) tek thread'de kalsin diye render thread'inde islenir. */
static volatile bool  g_open = false;
static volatile int   g_toggle = 0;
static HANDLE        g_hkThread = NULL;
static bool  g_ready = false, g_unload = false;
static std::string g_log;
static HWND g_wnd = nullptr;
static WNDPROC g_origProc = nullptr;
static DWORD   g_pid = 0;              /* watermark icin */
static ImVec2  g_dragO = { 0, 0 };     /* menu surukleme ofseti */
static bool    g_dragOn = false;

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
static bool g_cursorHooked = false;

static BOOL __stdcall hk_setpos(int x, int y)
{
    if (g_open) return TRUE;                 /* menu acikken merkeze cekmesin */
    return g_oSetPos(x, y);
}
static BOOL __stdcall hk_clip(const RECT* r)
{
    if (g_open) return g_oClip(NULL);         /* kirpmayi birak */
    return g_oClip(r);
}
static int __stdcall hk_show(BOOL s)
{
    int r = g_oShow(s);
    /* sayac her cagrida 1 degisir; negatiflestiginde durur -> sonsuz degil */
    if (g_open) while (r < 0) r = g_oShow(TRUE);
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

/* 1 sinif / 5 alan / 1 liste (spec) */
struct Offs {
    uintptr_t speed = 0, recoil = 0, ammo = 0, team = 0, health = 0, list = 0;
    void* cls = nullptr;        /* cozulen tek aday */
    void* listField = nullptr;  /* liste alaninin field objesi (static okuma) */
    bool fromIni = false;
};

static Offs g_off;
static std::vector<void*> g_images;
static std::map<std::string, void*> g_classes;
static std::vector<void*> g_players;
static void* g_local = nullptr;
static int g_localTeam = 0;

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
    bool wmOn = true;              /* watermark ac/kapa */
    int  theme = 0;                /* 0 normal, 1 sikik, 2 ferah */
    float mx = 24.f, my = 96.f;    /* menu konumu (hatirlanir) */
};
static Cfg cfg;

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

/* Tek log yolu: g_log (menu) + C:\zula\cheat.log (kanit).
   CAP ortak - Note ile NoteBig arasinda tutarsiz silinme olmasin. */
#define LOG_CAP 40000
static void log_push(const char* b)
{
    g_log += b;
    g_log += "\n";
    if (g_log.size() > LOG_CAP) g_log.erase(0, g_log.size() - LOG_CAP);

    std::ofstream f("C:\\zula\\cheat.log", std::ios::app);
    if (f) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        f << "[" << t.wHour << ":" << t.wMinute << ":" << t.wSecond << "] " << b << "\n";
    }
}

static void Note(const char* fmt, ...)
{
    char b[256];
    va_list a;
    va_start(a, fmt);
    /* vsprintf_s TASA DA PROCESS'i oldurur -> _TRUNCATE ile guvenli kes */
    vsnprintf_s(b, sizeof(b), _TRUNCATE, fmt, a);
    va_end(a);
    log_push(b);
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
        { "SetCursorPos", (void*)hk_setpos, (void**)&g_oSetPos },
        { "ClipCursor",   (void*)hk_clip,   (void**)&g_oClip   },
        { "ShowCursor",   (void*)hk_show,   (void**)&g_oShow   },
    };
    int ok = 0;
    for (auto& t : tb) {
        void* tgt = (void*)GetProcAddress(u, t.n);
        if (!tgt) continue;
        if (MH_CreateHook(tgt, t.det, t.org) == MH_OK &&
            MH_EnableHook(tgt) == MH_OK) ok++;
    }
    g_cursorHooked = (ok == 3);
    Note("[fare] user32 hook %d/3 (SetCursorPos/ClipCursor/ShowCursor)", ok);
}

/* INSERT acilista: kirpmayi birak, imleci pencere merkezine al, sayaci ac. */
static void menu_open_side()
{
    hook_user32();
    if (g_oClip) g_oClip(NULL);
    if (g_oShow) { int r = 0; while ((r = g_oShow(TRUE)) < 0) {} }
    if (g_oSetPos && g_wnd) {
        RECT r;
        if (GetWindowRect(g_wnd, &r))
            g_oSetPos((r.left + r.right) / 2, (r.top + r.bottom) / 2);
    }
    Note("[fare] menu acildi - imlec serbest");
}

/* INSERT kapanista: sayaci oyunun istedigi yere gotur (gerisi oyunun
   kendi ClipCursor/ShowCursor cagrisiyla bir sonraki karede kurulur). */
static void menu_close_side()
{
    if (g_oShow) { int r = 0; while ((r = g_oShow(FALSE)) >= 0) {} }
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
    g_ga = GetModuleHandleA("GameAssembly.dll");
    if (!g_ga) {
        /* bekleme dongusu 500 ms'de bir donuyor - log spam'i engelle:
           ilk 4 deneme + her 20. deneme yazar. */
        static int miss = 0;
        miss++;
        if (miss <= 4 || miss % 20 == 0)
            Note("[-] GameAssembly yok (deneme %d/120)", miss);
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
static void menu();
static void tick();
static void cfg_load();
static void cfg_save();

/* README ile ayni yol: C:\zula\cheat.ini (metin, key=value)
   Daha once goreli "zula.cfg" + binary dump idi - README ile uyusmuyordu. */
static const char* CFG_PATH = "C:\\zula\\cheat.ini";

static void cfg_save()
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
      << "wmOn="     << (cfg.wmOn     ? 1 : 0) << "\n"
      << "theme="    << cfg.theme     << "\n"
      << "mx="       << cfg.mx        << "\n"
      << "my="       << cfg.my        << "\n";
}

static void cfg_load()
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
        else if (k == "wmOn")      { is >> t; cfg.wmOn = (t != 0); }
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

/* ================= BOLUM 2: tasarim =================
   Tek vurgu rengi, koyu zemin, ince kenarlik. Gokkusaigi + golge kalabaligi
   "premium" degil, ucuz durur.
   Palet (kabul 5: menu'de varsayilan ImGui goruntusu KALMAZ): */
static const ImVec4 C_BG    = { 14/255.f, 15/255.f, 18/255.f, 0.98f };  /* #0E0F12 */
static const ImVec4 C_CARD  = { 22/255.f, 24/255.f, 29/255.f, 1.00f };  /* #16181D */
static const ImVec4 C_FRAME = { 33/255.f, 36/255.f, 48/255.f, 1.00f };  /* #212430 */
static const ImVec4 C_TEXT  = { 224/255.f,229/255.f,236/255.f,1.00f };  /* #E0E5EC */
static const ImVec4 C_DIM   = { 115/255.f,120/255.f,128/255.f,1.00f };  /* #737880 */
static const ImVec4 C_ACC   = { 89/255.f, 199/255.f,255/255.f,1.00f };  /* #59C7FF */
static const ImVec4 C_ACCD  = { 42/255.f, 110/255.f,143/255.f,1.00f };  /* #2A6E8F */
#define ACCU IM_COL32(89, 199, 255, 255)

/* olculer (kabul: 460x430, baslik 34, durum 24, toggle 34x18, slider 6) */
#define M_W      460.f
#define M_H      430.f
#define M_TITLE  34.f
#define M_STATUS 24.f

static void style_premium()
{
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 10.f; s.ChildRounding = 8.f; s.FrameRounding = 6.f;
    s.GrabRounding = 6.f;    s.ScrollbarRounding = 6.f;
    s.WindowPadding = { 16, 14 }; s.FramePadding = { 10, 6 };
    s.ItemSpacing = { 10, 9 };    s.WindowBorderSize = 1.f;
    s.ScrollbarSize = 8.f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg]       = C_BG;
    c[ImGuiCol_ChildBg]        = C_CARD;
    c[ImGuiCol_Border]         = { 1, 1, 1, 0.07f };
    c[ImGuiCol_PopupBg]        = C_CARD;
    c[ImGuiCol_FrameBg]        = C_FRAME;
    c[ImGuiCol_FrameBgHovered] = { 0.180f, 0.190f, 0.220f, 1.00f };
    c[ImGuiCol_FrameBgActive]  = { 0.220f, 0.235f, 0.270f, 1.00f };
    c[ImGuiCol_Text]           = C_TEXT;
    c[ImGuiCol_TextDisabled]   = C_DIM;
    c[ImGuiCol_CheckMark]      = C_ACC;
    c[ImGuiCol_SliderGrab]     = C_ACC;
    c[ImGuiCol_SliderGrabActive] = C_ACC;
    c[ImGuiCol_Button]         = C_FRAME;
    c[ImGuiCol_ButtonHovered]  = { 0.200f, 0.215f, 0.250f, 1.00f };
    c[ImGuiCol_ButtonActive]   = C_ACCD;
    c[ImGuiCol_Header]         = C_FRAME;
    c[ImGuiCol_HeaderHovered]  = { 0.200f, 0.215f, 0.250f, 1.00f };
    c[ImGuiCol_HeaderActive]   = C_ACCD;
    c[ImGuiCol_Separator]      = { 1, 1, 1, 0.06f };
    c[ImGuiCol_ResizeGrip]    = C_FRAME;
    c[ImGuiCol_TitleBg]        = C_BG;
    c[ImGuiCol_TitleBgActive]  = C_BG;
    c[ImGuiCol_ScrollbarBg]    = C_CARD;
    c[ImGuiCol_ScrollbarGrab]  = C_FRAME;
    c[ImGuiCol_ScrollbarGrabHovered] = { 0.200f, 0.215f, 0.250f, 1.00f };
    c[ImGuiCol_ScrollbarGrabActive]  = C_ACCD;
    c[ImGuiCol_PlotHistogram]  = C_ACC;
    /* tab (1.93: TabActive -> TabSelected) - ayni vurgu rengi */
    c[ImGuiCol_Tab]               = { 0.090f, 0.095f, 0.110f, 1.00f };
    c[ImGuiCol_TabHovered]        = { 0.349f, 0.780f, 1.000f, 0.35f };
    c[ImGuiCol_TabSelected]       = { 0.145f, 0.153f, 0.175f, 1.00f };
    c[ImGuiCol_TabSelectedOverline] = C_ACC;
    c[ImGuiCol_TabDimmed]         = { 0.080f, 0.085f, 0.100f, 1.00f };
    c[ImGuiCol_TabDimmedSelected] = { 0.120f, 0.127f, 0.145f, 1.00f };
}

/* Tema yogunlugu: 0 normal / 1 sikik / 2 ferah (Bolum 3 - Sistem). */
static void apply_theme()
{
    ImGuiStyle& s = ImGui::GetStyle();
    if (cfg.theme == 1) {
        s.WindowPadding = { 12, 10 }; s.ItemSpacing = { 8, 6 };  s.FramePadding = { 8, 5 };
        s.ScrollbarSize = 7.f;
    } else if (cfg.theme == 2) {
        s.WindowPadding = { 20, 18 }; s.ItemSpacing = { 12, 12 }; s.FramePadding = { 12, 7 };
        s.ScrollbarSize = 9.f;
    } else {
        s.WindowPadding = { 16, 14 }; s.ItemSpacing = { 10, 9 }; s.FramePadding = { 10, 6 };
        s.ScrollbarSize = 8.f;
    }
}

/* Font: Turkce glifler dahil. Fallback zinciri (kabul 7: yuklenemezse COKMEZ):
   1) segoeui.ttf 16px  2) segoeui.ttf 14px  3) varsayilan + log uyarisi.
   NOT: bu ImGui surumunde (1.93.1) GetGlyphRangesTurkish() YOK -> ozel aralik. */
static void font_tr()
{
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;      /* imgui.ini oyunun CWD'sine YAZILMAZ */
    static const ImWchar tr[] = {
        0x0020, 0x00FF,   /* Basic Latin + Latin-1 Supplement (Turkce o,u,c,I) */
        0x0100, 0x017F,   /* Latin Extended-A (Turkce g, I noktali, s alttildi) */
        0,
    };
    static const char* paths[] = {
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\segoeuib.ttf",   /* 2. deneme: bold (yuksek ihtimal var) */
    };
    for (int i = 0; i < 2; i++) {
        ImFontConfig fc;
        fc.OversampleH = 2;
        fc.PixelSnapH = true;
        ImFont* f = io.Fonts->AddFontFromFileTTF(paths[i], 16.f, &fc, tr);
        if (f) {
            Note("[imgui] font: %s 16px (turkce aralik)", paths[i]);
            return;
        }
    }
    Note("[-] [imgui] segoeui.ttf bulunamadi - varsayilan font, "
         "Turkce karakterler bozuk gorunebilir");
}

/* --- olcu/yarim yardimcilari --- */
static float minf(float a, float b) { return a < b ? a : b; }
static float maxf(float a, float b) { return a > b ? a : b; }
static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static ImVec4 lerpc(const ImVec4& a, const ImVec4& b, float t)
{
    return { lerpf(a.x, b.x, t), lerpf(a.y, b.y, t),
             lerpf(a.z, b.z, t), lerpf(a.w, b.w, t) };
}
static ImU32 colu(const ImVec4& c) { return ImGui::ColorConvertFloat4ToU32(c); }

/* Toggle: 34x18, top 180 ms ease-out (lerp - sicrama yok),
   hover 120 ms lerp, aktifken %100 vurgu.
   offsiz = offset yok: tklaNAbilir ama etkisiz (kabul 4) -> sönük görünüm. */
static bool toggle(const char* label, bool* v, bool offsiz = false)
{
    ImGui::PushID(label);
    const float W = 34.f, H = 18.f;
    ImVec2 p = ImGui::GetCursorScreenPos();
    /* satir hizasi: toggle, metnin dikey ortasinda */
    p.y += (ImGui::GetTextLineHeightWithSpacing() - H) * 0.5f;
    ImGui::SetCursorScreenPos(p);
    ImGui::InvisibleButton("##t", ImVec2(W, H));
    bool clicked = ImGui::IsItemClicked();      /* offsiz olsa da tiklanabilir */
    if (clicked) *v = !*v;
    bool hov = ImGui::IsItemHovered();
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    static std::map<ImGuiID, float> anim, hovA;
    ImGuiID id = ImGui::GetID("##t");
    float& t = anim[id];
    float& h = hovA[id];
    float dt = ImGui::GetIO().DeltaTime;
    t += (((*v) ? 1.f : 0.f) - t) * minf(1.f, dt / 0.18f * 2.f);  /* ~180 ms */
    h += ((hov ? 1.f : 0.f) - h) * minf(1.f, dt / 0.12f * 2.f);    /* ~120 ms */

    /* taban: kapali C_FRAME -> hover'da vurguya %35 lerp; acikken %100 vurgu */
    ImVec4 base = *v ? C_ACC : C_FRAME;
    if (!*v) base = lerpc(base, C_ACC, h * 0.35f);
    base.w = offsiz ? 0.40f : 1.f;

    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled(p, { p.x + W, p.y + H }, colu(base), H * 0.5f);
    float ball = 3.f + t * (W - H);                 /* konum lerp */
    d->AddCircleFilled({ p.x + ball, p.y + H * 0.5f }, H * 0.5f - 2.5f,
                       offsiz ? IM_COL32(200, 205, 212, 140)
                              : IM_COL32(240, 244, 250, 255));

    ImGui::SameLine(0, 10);
    ImGui::AlignTextToFramePadding();
    if (offsiz)
        ImGui::TextDisabled("%s", label);      /* sönük metin */
    else
        ImGui::TextUnformatted(label);
    ImGui::PopID();
    return clicked;
}

/* Slider: ray 6 px C_FRAME yuvarlak, dolgu vurgu GRADYANI,
   tutamac 12 px daire (suruklerken parlar), ustunde sag yasli deger. */
static bool slider_f(const char* label, float* v, float mn, float mx, const char* fmt,
                      bool disabled = false)
{
    ImGui::PushID(label);
    ImDrawList* d = ImGui::GetWindowDrawList();
    float avail = ImGui::GetContentRegionAvail().x;

    /* ust satir: label solda, deger sag yasli */
    ImVec2 top = ImGui::GetCursorScreenPos();
    char buf[64];
    snprintf(buf, sizeof(buf), fmt, *v);
    ImVec2 vs = ImGui::CalcTextSize(buf);
    ImGui::TextUnformatted(label);
    d->AddText({ top.x + avail - vs.x, top.y }, colu(C_DIM), buf);

    /* etkilesim alani */
    const float RW = avail, RH = 18.f, TH = 6.f;
    ImVec2 rp = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##s", ImVec2(RW, RH));
    bool hov = ImGui::IsItemHovered();
    bool held = ImGui::IsItemActive() && ImGui::IsMouseDown(0);  /* offsiz olsa da tklaNAbilir */
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (held) {
        float nt = clampf((ImGui::GetIO().MousePos.x - rp.x) / RW, 0.f, 1.f);
        *v = mn + nt * (mx - mn);
    }

    float cy = rp.y + RH * 0.5f;
    float t = clampf((*v - mn) / (mx - mn), 0.f, 1.f);
    float w = RW * t;
    float a = disabled ? 0.40f : 1.f;

    /* ray */
    d->AddRectFilled({ rp.x, cy - TH * 0.5f }, { rp.x + RW, cy + TH * 0.5f },
                     IM_COL32(33, 36, 48, (int)(255 * a)), TH * 0.5f);
    /* dolgu: gradyan vurgu -> vurgu-sonuk */
    if (w > 1.f)
        d->AddRectFilledMultiColor({ rp.x, cy - TH * 0.5f }, { rp.x + w, cy + TH * 0.5f },
                                   IM_COL32(89, 199, 255, (int)(255 * a)),
                                   IM_COL32(42, 110, 143, (int)(255 * a)),
                                   IM_COL32(42, 110, 143, (int)(255 * a)),
                                   IM_COL32(89, 199, 255, (int)(255 * a)));
    /* tutamac: 12 px daire; suruklerken/hover'da parlar (beyaza lerp) */
    ImVec4 k = disabled ? lerpc(C_DIM, C_TEXT, 0.5f) : C_TEXT;
    k = lerpc(k, ImVec4(1, 1, 1, 1), (held ? 1.f : hov ? 0.55f : 0.f) * 0.35f);
    k.w = a;
    d->AddCircleFilled({ rp.x + w, cy }, 6.f, colu(k), 24);

    ImGui::PopID();
    return held;
}

/* Kart: zemin + 1 px kenarlik (Child), baslik 11 px harf aralikli BUYUK HARF,
   altinda 4 px bosluk, sonra icerik. Icerik yuksekligi cagiran verir:
   toggle satiri ~30, slider satiri ~55, buton/combo satiri ~40. */
static void spaced_upper(const char* s, ImU32 col)
{
    /* ImGui'de letter-spacing yok -> karakterler arasina 1 px bosluk */
    ImDrawList* d = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float x = p.x;
    for (const char* c = s; *c; c++) {
        if (c != s) x += 1.f;
        ImVec2 sz = ImGui::CalcTextSize(c, c + 1);
        d->AddText({ x, p.y }, col, c, c + 1);
        x += sz.x;
    }
    ImGui::Dummy(ImVec2(maxf(x - p.x, 1.f), ImGui::GetTextLineHeight()));
}

static void card_begin(const char* title, float contentH, bool offsiz = false)
{
    ImGui::PushID(title);
    const float PAD = 12.f;
    float h = PAD + 20.f /*baslik*/ + 4.f + contentH + PAD;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { PAD, PAD });
    ImGui::BeginChild("##card", ImVec2(0, h), true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    spaced_upper(title, colu(C_DIM));
    ImGui::Dummy(ImVec2(0, 4.f));
    if (offsiz) {
        ImGui::TextDisabled("offset yok");
        ImGui::Dummy(ImVec2(0, 4.f));
    }
}
static void card_end()
{
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopID();
}

/* ---- ozel sekmeler: ikon 14x14 vektor + aktif alt cizgi 2 px (120 ms) ---- */
static int   g_tabSel = 0;
static float g_tabAnim[4] = { 0, 0, 0, 0 };

static void icon_draw(int id, ImVec2 p, float s, ImU32 col)
{
    ImDrawList* d = ImGui::GetWindowDrawList();
    if (id == 0) {                                  /* kutu = Gorsel */
        d->AddRect({ p.x + 1, p.y + 2.5f }, { p.x + s - 1, p.y + s - 2.5f },
                   col, 2.5f, 0, 1.6f);
    } else if (id == 1) {                           /* arti = Nisan */
        d->AddLine({ p.x + s * 0.5f, p.y + 2 }, { p.x + s * 0.5f, p.y + s - 2 }, col, 1.8f);
        d->AddLine({ p.x + 2, p.y + s * 0.5f }, { p.x + s - 2, p.y + s * 0.5f }, col, 1.8f);
    } else if (id == 2) {                           /* kisi = Oyuncu */
        d->AddCircleFilled({ p.x + s * 0.5f, p.y + s * 0.32f }, 2.8f, col, 12);
        d->PathArcTo({ p.x + s * 0.5f, p.y + s * 0.95f }, 4.6f,
                      3.14159f + 0.45f, 6.28318f - 0.45f, 12);
        d->PathStroke(col, 0, 1.8f);
    } else {                                        /* disli = Sistem */
        ImVec2 c = { p.x + s * 0.5f, p.y + s * 0.5f };
        d->AddCircle(c, 3.4f, col, 12, 1.7f);
        for (int i = 0; i < 6; i++) {
            float a = i * 1.04719f;                 /* 60 derece */
            d->AddLine({ c.x + 3.4f * cosf(a), c.y + 3.4f * sinf(a) },
                       { c.x + 5.8f * cosf(a), c.y + 5.8f * sinf(a) }, col, 1.7f);
        }
    }
}

static bool tab_btn(const char* label, int id)
{
    ImGui::PushID(label);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float h = 30.f;
    ImVec2 ts = ImGui::CalcTextSize(label);
    float w = 6.f + 14.f + 6.f + ts.x + 12.f;
    ImGui::InvisibleButton("##tab", ImVec2(w, h));
    bool sel = (g_tabSel == id);
    bool hov = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked() && !hov) { /* dead */ }
    if (ImGui::IsItemClicked()) g_tabSel = id;

    float dt = ImGui::GetIO().DeltaTime;
    float& a = g_tabAnim[id];
    a += (((g_tabSel == id) ? 1.f : 0.f) - a) * minf(1.f, dt / 0.12f * 2.f);  /* 120 ms */

    float k = maxf(a, hov ? 0.6f : 0.f);
    ImVec4 lc = lerpc(C_DIM, C_ACC, k);
    ImDrawList* d = ImGui::GetWindowDrawList();
    icon_draw(id, { p.x + 6, p.y + (h - 14.f) * 0.5f }, 14.f, colu(lc));
    d->AddText({ p.x + 26.f, p.y + (h - ts.y) * 0.5f }, colu(lc), label);

    /* aktif alt cizgi: 2 px vurgu, 120 ms genisler (merkezden) */
    float uw = w * a;
    if (uw > 0.6f)
        d->AddRectFilled({ p.x + (w - uw) * 0.5f, p.y + h - 2.f },
                         { p.x + (w + uw) * 0.5f, p.y + h }, ACCU, 1.f);
    ImGui::PopID();
    ImGui::SameLine(0, 6.f);
    return sel;
}

/* Bolum basligi (kart disindaki ayirici baslik yerine kart basligi kullanilir) */
static void card(const char* t)
{
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, C_DIM);
    ImGui::TextUnformatted(t);
    ImGui::PopStyleColor();
    ImGui::Spacing();
}

/* Sol ust kose watermark: kart zemini 0.55 alfa, ZULA vurgu + v0.2/fps/pid. */
static void watermark()
{
    if (!cfg.wmOn) return;
    ImGui::SetNextWindowPos({ 16, 16 });
    ImGui::SetNextWindowBgAlpha(0.55f);
    ImGui::Begin("##wm", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::TextColored(C_ACC, "ZULA");
    ImGui::SameLine();
    ImGui::TextDisabled("v0.2 | %.0f fps | pid %lu",
                        ImGui::GetIO().Framerate, g_pid);
    ImGui::End();
}

/* ---------------- menu ---------------- */
static void menu_open_side();    /* (Bolum 1) imleci serbest birak */
static void menu_close_side();

/* ================= BOLUM 3: moduller =================
   Her modul Off'ta alan bekler. Alan cozulmemisse modul listelenir,
   "offset yok" yazar (hicbiri GIZLENMEZ - kabul 4). */
static bool off_ok(const char* alan)
{
    if (!strcmp(alan, "speed"))  return g_off.speed  != 0;
    if (!strcmp(alan, "recoil")) return g_off.recoil != 0;
    if (!strcmp(alan, "ammo"))   return g_off.ammo   != 0;
    if (!strcmp(alan, "team"))   return g_off.team   != 0;
    if (!strcmp(alan, "health")) return g_off.health != 0;
    if (!strcmp(alan, "list"))   return g_off.list   != 0;
    return true;   /* Sistem modulu offset beklemez */
}
static int mod_ready_count()
{
    bool g = off_ok("list") && off_ok("health") && off_ok("team");
    bool n = off_ok("team") && off_ok("health");
    bool o = off_ok("speed") && off_ok("ammo") && off_ok("recoil") && off_ok("health");
    return (g ? 1 : 0) + (n ? 1 : 0) + (o ? 1 : 0) + 1;   /* +Sistem: her zaman hazir */
}

/* tus atamasi: butona basinca bir sonraki tiklanan tus atanir */
static int g_keyCap = 0;
static void key_capture()
{
    if (!g_keyCap) return;
    for (int k = 1; k < 256; k++) {
        if (k == VK_ESCAPE) continue;
        if (GetAsyncKeyState(k) & 0x8000) {
            if (g_keyCap == 1) cfg.aimKey = k;
            else               cfg.menuKey = k;
            g_keyCap = 0;
            cfg_save();
            break;
        }
    }
}

static void offset_tablosu()
{
    struct { const char* ad; uintptr_t v; const char* notu; } rows[] = {
        {"entity listesi (ring)", g_off.list,   "0x265E6C"},
        {"health",                g_off.health, "Asem 2 dump"},
        {"takim (skill slotu)",   g_off.team,   "Asem 2 diff"},
        {"speed",                 g_off.speed,  "offsets.ini"},
        {"recoil (sekme yok)",    g_off.recoil, "offsets.ini"},
        {"ammo",                  g_off.ammo,   "offsets.ini"},
        {"kamera (view)",         1,            "EV +0x918"},
        {"yerel oyuncu (me)",     1,            "EV +0x928"},
    };
    const float col1 = 170.f, col2 = 96.f;
    for (auto& r : rows) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        bool ok = (r.v != 0);
        ImGui::Dummy({ 0, 17.f });
        ImGui::GetWindowDrawList()->AddText({ p.x + 2, p.y }, colu(C_TEXT), r.ad);
        ImGui::GetWindowDrawList()->AddText({ p.x + col1, p.y },
            ok ? IM_COL32(80, 220, 120, 255) : IM_COL32(235, 80, 80, 255),
            ok ? "COZULDU" : "YOK");
        ImGui::GetWindowDrawList()->AddText({ p.x + col1 + col2, p.y },
            colu(C_DIM), r.notu);
    }
}

/* Sekme icerikleri: her modul kendi offset'iyle, yoksa offset yok. */
static void menu_tab()
{
    key_capture();

    if (g_tabSel == 0) {
        bool off = !(off_ok("list") && off_ok("health") && off_ok("team"));

        card_begin("ESP", 8 * 30.f, off);
        toggle("Kutu",        &cfg.box, off);
        toggle("Isim",        &cfg.nm, off);
        toggle("Mesafe",      &cfg.dist, off);
        toggle("Can cubugu",  &cfg.hpBar, off);
        toggle("Takim rengi", &cfg.teamColor, off);
        toggle("Sadece takim",&cfg.teamOnly, off);
        toggle("Snapline",    &cfg.snapline, off);
        toggle("Kafa noktasi",&cfg.headDot, off);
        card_end();

        card_begin("Cizim", 3 * 55.f, off);
        slider_f("Cizim mesafesi",   &cfg.espDist,  20.f, 500.f, "%.0f", off);
        slider_f("Dolgu saydamligi", &cfg.fillA,    0.f, 1.f,   "%.2f", off);
        slider_f("FOV cemberi",      &cfg.circleFov,1.f, 30.f,  "%.1f", off);
        card_end();

        card_begin("ESP anahtari", 30.f, off);
        toggle("Tus basiliyken ESP", &cfg.espKey, off);
        card_end();
    }
    else if (g_tabSel == 1) {
        bool off = !(off_ok("team") && off_ok("health"));

        card_begin("Aimbot", 5 * 30.f, off);
        toggle("Aimbot ac",      &cfg.aim, off);
        toggle("Yumusatma",      &cfg.aimSmooth, off);
        toggle("Kafa onceligi",  &cfg.aimHead, off);
        toggle("Takim filtresi", &cfg.aimTeam, off);
        toggle("Tus basiliyken", &cfg.aimHold, off);
        card_end();

        card_begin("Hedef", 40.f + 3 * 55.f, off);
        {
            const char* hz[] = { "En yakin", "En az can" };
            ImGui::SetNextItemWidth(-1.f);
            ImGui::Combo("Hedef secimi", &cfg.aimTarget, hz, 2);
        }
        slider_f("Menzil siniri",     &cfg.aimRange, 50.f, 1000.f, "%.0f", off);
        slider_f("Dikey sinirlama",   &cfg.aimTilt,  30.f, 89.f,   "%.0f", off);
        slider_f("Aim FOV",           &cfg.fov,      1.f,  30.f,   "%.1f", off);
        card_end();

        card_begin("Tus atamasi", 40.f, off);
        if (ImGui::Button(g_keyCap == 1 ? "  Tusuna bas...  " : "  Tusu degistir  "))
            g_keyCap = 1;
        ImGui::SameLine();
        ImGui::TextDisabled("tus: 0x%02X", cfg.aimKey);
        card_end();
    }
    else if (g_tabSel == 2) {
        bool off = !(off_ok("speed") && off_ok("ammo") && off_ok("recoil") &&
                     off_ok("health"));

        card_begin("Silah", 3 * 30.f, off);
        toggle("Sekme yok",     &cfg.noRecoil, off);
        toggle("Mermi",          &cfg.ammo, off);
        toggle("Can sabitleme",  &cfg.hpLock, off);
        card_end();

        card_begin("Hiz", 30.f + 55.f, off);
        toggle("Hiz ac", &cfg.speed, off);
        slider_f("Carpan", &cfg.speedVal, 1.f, 8.f, "%.1f", off);
        card_end();

        /* pozisyon alaninin offset'i henuz yok (Asem 2 cikaracak) -> offset yok */
        card_begin("Pozisyon", 30.f + 2 * 40.f, true);
        toggle("Pozisyon hatirla", &cfg.posMem, true);
        if (ImGui::Button("  Kaydet  ")) {
            cfg.posX = 0; cfg.posY = 0; cfg.posZ = 0;   /* alan yok: etkisiz */
            cfg.posMem = true; cfg_save();
        }
        ImGui::SameLine();
        if (ImGui::Button("  Geri yukle  ")) { /* offset yok -> etkisiz */ }
        card_end();
    }
    else {
        card_begin("Menu", 40.f + 30.f + 40.f);
        if (ImGui::Button(g_keyCap == 2 ? "  Tusuna bas...  " : "  Menu tusu  "))
            g_keyCap = 2;
        ImGui::SameLine();
        ImGui::TextDisabled("aktif: 0x%02X (INSERT)", cfg.menuKey);
        toggle("Watermark", &cfg.wmOn);
        {
            const char* tm[] = { "Normal", "Sikik", "Ferah" };
            ImGui::SetNextItemWidth(-1.f);
            ImGui::Combo("Tema yogunlugu", &cfg.theme, tm, 3);
        }
        card_end();

        card_begin("Config", 3 * 40.f);
        if (ImGui::Button("  Kaydet  ")) { cfg_save(); Note("[config] kaydedildi"); }
        if (ImGui::Button("  Yukle    ")) { cfg_load(); Note("[config] yuklendi"); }
        if (ImGui::Button("  Sifirla  ")) { Cfg e{}; cfg = e; cfg_save(); Note("[config] sifirlandi"); }
        card_end();

        card_begin("Log", 118.f);
        {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 8, 8 });
            ImGui::BeginChild("##log", { 0, 94 }, true);
            /* son 200 satir */
            size_t pos = g_log.size();
            for (int n = 0; n < 200 && pos > 0; n++) {
                size_t p2 = g_log.rfind('\n', pos - 1);
                if (p2 == std::string::npos) { pos = 0; break; }
                pos = p2 + 1;
            }
            ImGui::TextUnformatted(g_log.c_str() + pos, g_log.c_str() + g_log.size());
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.f);
            ImGui::EndChild();
            ImGui::PopStyleVar();
        }
        card_end();

        card_begin("Offset tablosu", 8 * 17.f + 4.f);
        offset_tablosu();
        card_end();
    }
}

static void menu()
{
    if (!g_open) return;

    /* konum hatirlanir (config'e yazilir); ekran disina tasmasin */
    ImGui::SetNextWindowPos({ cfg.mx, cfg.my }, ImGuiCond_Always);
    ImGui::SetNextWindowSize({ M_W, M_H }, ImGuiCond_FirstUseEver);
    ImGui::Begin("zula", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings);

    ImDrawList* d = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    const ImGuiStyle& st = ImGui::GetStyle();

    /* ---- baslik seridi 34 px ---- */
    d->AddRectFilled({ wp.x + 1, wp.y + 1 }, { wp.x + ws.x - 1, wp.y + M_TITLE },
                     colu(C_CARD), st.WindowRounding, ImDrawFlags_RoundCornersTop);
    d->AddLine({ wp.x + 1, wp.y + M_TITLE }, { wp.x + ws.x - 1, wp.y + M_TITLE },
               IM_COL32(255, 255, 255, 17));

    /* surukleme alani (X butonu disinda) */
    ImGui::SetCursorScreenPos({ wp.x + 8, wp.y + 1 });
    ImGui::InvisibleButton("##drag", ImVec2(ws.x - 16.f - 26.f, M_TITLE - 2.f));
    if (ImGui::IsItemClicked()) {
        ImVec2 m = ImGui::GetIO().MousePos;
        g_dragO.x = m.x - cfg.mx;  g_dragO.y = m.y - cfg.my;
        g_dragOn = true;
    }
    if (g_dragOn && ImGui::IsItemActive() && ImGui::IsMouseDown(0)) {
        ImVec2 m = ImGui::GetIO().MousePos;
        cfg.mx = clampf(m.x - g_dragO.x, 0.f, ImGui::GetIO().DisplaySize.x - M_W);
        cfg.my = clampf(m.y - g_dragO.y, 0.f, ImGui::GetIO().DisplaySize.y - M_H);
    }
    if (!ImGui::IsItemActive()) g_dragOn = false;

    d->AddText({ wp.x + 16, wp.y + (M_TITLE - 16.f) * 0.5f }, ACCU, "ZULA");
    {
        char fb[64];
        snprintf(fb, sizeof(fb), "%.0f fps", ImGui::GetIO().Framerate);
        ImVec2 fs = ImGui::CalcTextSize(fb);
        d->AddText({ wp.x + ws.x - 26.f - 8.f - fs.x, wp.y + (M_TITLE - fs.y) * 0.5f },
                   colu(C_DIM), fb);
    }

    /* kapatma X */
    ImGui::SetCursorScreenPos({ wp.x + ws.x - 1 - 26.f, wp.y + 1 });
    ImGui::InvisibleButton("##x", ImVec2(26.f, M_TITLE - 2.f));
    {
        bool hx = ImGui::IsItemHovered();
        float cx = wp.x + ws.x - 1 - 13.f, cy = wp.y + M_TITLE * 0.5f;
        float r = 5.f;
        ImU32 c = hx ? ACCU : IM_COL32(115, 120, 128, 255);
        d->AddLine({ cx - r, cy - r }, { cx + r, cy + r }, c, 1.6f);
        d->AddLine({ cx + r, cy - r }, { cx - r, cy + r }, c, 1.6f);
        if (ImGui::IsItemClicked()) { g_open = false; menu_close_side(); cfg_save(); }
    }

    /* ---- sekme cubugu ---- */
    ImGui::SetCursorScreenPos({ wp.x + 16, wp.y + M_TITLE + 6 });
    tab_btn("Gorsel", 0);
    tab_btn("Nisan", 1);
    tab_btn("Oyuncu", 2);
    tab_btn("Sistem", 3);
    ImGui::SameLine();
    {
        ImVec2 sp = ImGui::GetCursorScreenPos();
        d->AddLine({ sp.x + 4, sp.y + 6 }, { sp.x + 4, sp.y + 24 },
                   IM_COL32(255, 255, 255, 15));
    }

    /* ---- icerik alani (scroll serbest - kartlar alani asabilir) ---- */
    apply_theme();
    float top = M_TITLE + 6.f + 30.f + 6.f;
    ImGui::SetCursorScreenPos({ wp.x + 16, wp.y + top });
    ImGui::BeginChild("##body",
                      ImVec2(ws.x - 32.f, ws.y - top - M_STATUS - 8.f), false);

    menu_tab();
    ImGui::EndChild();

    /* ---- durum cubugu 24 px ---- */
    {
        ImVec2 sb0 = { wp.x + 1, wp.y + ws.y - 1.f - M_STATUS };
        ImVec2 sb1 = { wp.x + ws.x - 1, wp.y + ws.y - 1 };
        d->AddRectFilled(sb0, sb1, colu(C_CARD), st.WindowRounding,
                         ImDrawFlags_RoundCornersBottom);
        d->AddLine({ sb0.x, sb0.y }, { sb1.x, sb0.y }, IM_COL32(255, 255, 255, 15));
        char sb[160];
        int mods = mod_ready_count();
        snprintf(sb, sizeof(sb), "build 0.2 | pid %lu | modul %d/4%s",
                 g_pid, mods, mods < 4 ? " | offset yok" : "");
        d->AddText({ sb0.x + 14, sb0.y + (M_STATUS - ImGui::GetTextLineHeight()) * 0.5f },
                   colu(C_DIM), sb);
    }

    ImGui::End();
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
   ImGui koordinatlari pencere ISTEMCISINE gorelildir -> ScreenToClient sart. */
static void feed_input()
{
    if (!g_wnd) return;
    POINT p;
    if (!GetCursorPos(&p)) return;
    ScreenToClient(g_wnd, &p);
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent((float)p.x, (float)p.y);
    io.AddMouseButtonEvent(0, (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
    io.AddMouseButtonEvent(1, (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0);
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

static HRESULT __stdcall hk_Present9(IDirect3DDevice9* dev, const RECT* src, const RECT* dst,
                                     HWND wnd, const RGNDATA* dirty)
{
    long f = ++g_frames;
    if ((f % 120) == 0) Note("[*] present %ld", f);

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
        style_premium();          /* CreateContext'ten hemen sonra, bir kez */
        font_tr();                /* Turkce glifler + IniFilename=nullptr */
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

    ImGui_ImplDX9_NewFrame();
    ImGui_ImplWin32_NewFrame();
    if (g_open) feed_input();     /* odaktan bagimsiz girdi (SetForegroundWindow'a guvenme) */
    ImGui::NewFrame();
    if (g_ready) esp();
    watermark();                 /* menu acik olsa da gorunur */
    menu();
    ImGui::Render();
    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());

    return g_origPresent9(dev, src, dst, wnd, dirty);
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
        }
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
}

static HRESULT __stdcall hk_CreateDevice(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type,
                                         HWND focus, DWORD flags,
                                         D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out)
{
    Note("[dx9] hk_CreateDevice GIRIS ifc=%p", (void*)d3d);   /* mod 10 ayristirmasi */
    HRESULT hr = g_origCreateDev(d3d, adapter, type, focus, flags, pp, out);
    if (SUCCEEDED(hr) && out && *out) {
        Note("[dx9] CreateDevice yakalandi dev=%p", (void*)*out);
        hook_device(*out);
    }
    return hr;
}

static void hook_text_slot(const char* tag, void* tgt, LPVOID detour, LPVOID* orig);

static IDirect3D9* WINAPI hk_D3DCreate9(UINT sdk)
{
    IDirect3D9* d3d = ((t_d3dcreate)g_createO)(sdk);
    if (d3d && !g_d3dIfc) {
        void** vt = *(void***)d3d;
        if (g_dx9mode == 9) {
            /* Faz 9: sadece yakalama kaniti - vtable'a dokunulmaz */
            Note("[dx9] [faz9] Direct3DCreate9 yakalandi ifc=%p vt=%p slot16=%p (cevrilmedi)",
                 (void*)d3d, (void*)vt, vt ? vt[16] : nullptr);
            g_d3dIfc = d3d;
            return d3d;
        }
        if (g_dx9mode == 11) {
            /* Mod 11: vtable isaretcisine DOKUNULMAZ. Slot 16'nin isaret ettigi
               asil CreateDevice kodu (.text) MinHook ile yamalanir - ayni
               mekanizma Direct3DCreate9'da 60 sn guvenli kanitlanan. */
            hook_text_slot("CreateDevice(16)", vt ? vt[16] : nullptr,
                            (LPVOID)hk_CreateDevice, (LPVOID*)&g_origCreateDev);
            g_d3dIfc = d3d;
            return d3d;
        }
        if (vt && vt[16]) {
            memcpy(g_vtD3D, vt, sizeof(void*) * 17);   /* IDirect3D9 = 17 metod */
            g_origCreateDev = (t_createdev)g_vtD3D[16];
            g_vtD3D[16] = (void*)hk_CreateDevice;
            *(void**)d3d = g_vtD3D;
            g_d3dIfc = d3d;
            Note("[dx9] Direct3DCreate9 yakalandi ifc=%p -> CreateDevice(16) cevrildi",
                 (void*)d3d);
        }
    }
    return d3d;
}

/* Mod 11 yardimcisi: vtable slot'unun isaret ettigi asil kodu (.text) yamalar.
   Vtable isaretcisine DOKUNMAZ (mod 10'un oldurucu hatasi).
   Ayni hedefe ikinci kez denk gelirse ALREADY_CREATED kabul edilir. */
static void hook_text_slot(const char* tag, void* tgt, LPVOID detour, LPVOID* orig)
{
    if (!tgt) { Note("[-] %s slot hedefi yok", tag); return; }
    MH_STATUS rc = MH_CreateHook(tgt, detour, orig);
    if (rc == MH_ERROR_ALREADY_CREATED) {
        /* ayni hedefe ikinci halka da denk geldi; orig ilk seferde dolduruldu */
    } else if (rc != MH_OK) {
        Note("[-] %s .text hook olusturulamadi tgt=%p rc=%d", tag, tgt, (int)rc);
        return;
    }
    rc = MH_EnableHook(tgt);
    if (rc != MH_OK && rc != MH_ERROR_ENABLED) {   /* ikinci kez ENABLED doner */
        Note("[-] %s .text hook aktiflestirilemedi tgt=%p rc=%d", tag, tgt, (int)rc);
        return;
    }
    Note("[dx9] %s .text hook=%p (vtable cevrilmedi)", tag, tgt);
}

/* DX9Ex kullaniyorsa oyun Direct3DCreate9'u hic cagirmaz - ikinci halka.
   IDirect3D9Ex::CreateDeviceEx = 20 (d3d9.h'den sayildi). */
static HRESULT __stdcall hk_CreateDeviceEx(IDirect3D9Ex* d3d, UINT adapter, D3DDEVTYPE type,
                                           HWND focus, DWORD flags,
                                           D3DPRESENT_PARAMETERS* pp, D3DDISPLAYMODEEX* fs,
                                           IDirect3DDevice9Ex** out)
{
    HRESULT hr = g_origCreateDevEx(d3d, adapter, type, focus, flags, pp, fs, out);
    if (SUCCEEDED(hr) && out && *out) {
        Note("[dx9] CreateDeviceEx yakalandi dev=%p", (void*)*out);
        hook_device(*out);
    }
    return hr;
}

static HRESULT WINAPI hk_D3DCreate9Ex(UINT sdk, IDirect3D9Ex** out)
{
    HRESULT hr = ((t_d3dcreateex)g_createExO)(sdk, out);
    if (SUCCEEDED(hr) && out && *out && !g_d3dIfc) {
        void** vt = *(void***)out ? *(void***)*out : nullptr;
        if (g_dx9mode == 9) {
            Note("[dx9] [faz9] Direct3DCreate9Ex yakalandi ifc=%p vt=%p slot20=%p (cevrilmedi)",
                 (void*)*out, (void*)vt, vt ? vt[20] : nullptr);
            g_d3dIfc = *out;
            return hr;
        }
        if (g_dx9mode == 11) {
            /* .text MinHook: CreateDeviceEx(20) + CreateDevice(16) asil kodlari
               yamalanir (Ex arayuzu IDirect3D9'dan turer - motor hangisini
               cagirirsa cagirsin yakalanir). */
            hook_text_slot("CreateDevice(16)", vt ? vt[16] : nullptr,
                            (LPVOID)hk_CreateDevice, (LPVOID*)&g_origCreateDev);
            hook_text_slot("CreateDeviceEx(20)", vt ? vt[20] : nullptr,
                            (LPVOID)hk_CreateDeviceEx, (LPVOID*)&g_origCreateDevEx);
            g_d3dIfc = *out;
            return hr;
        }
        if (vt && vt[20]) {
            memcpy(g_vtD3DEx, vt, sizeof(void*) * 24);   /* IDirect3D9Ex = 22 metod */
            g_origCreateDevEx = (t_createdevex)g_vtD3DEx[20];
            g_vtD3DEx[20] = (void*)hk_CreateDeviceEx;
            *(void**)*out = g_vtD3DEx;
            g_d3dIfc = *out;
            Note("[dx9] Direct3DCreate9Ex yakalandi ifc=%p -> CreateDeviceEx(20) cevrildi",
                 (void*)*out);
        }
    }
    return hr;
}

static bool init_dx9()
{
    static bool tried = false;
    if (tried) return false;
    tried = true;

    Note("[dx9] 1/3 d3d9.dll");
    HMODULE d3d9 = LoadLibraryA("d3d9.dll");
    if (!d3d9) { Note("[-] d3d9.dll yuklenemedi hata=%lu", GetLastError()); return false; }

    g_createT = (void*)GetProcAddress(d3d9, "Direct3DCreate9");
    if (!g_createT) { Note("[-] Direct3DCreate9 export yok"); return false; }
    Note("[dx9] 2/3 Direct3DCreate9=%p hook olusturuluyor", g_createT);

    /* .text'e tek yama: bu export'un kopya-vtable ile kacirilmasi mumkun degil
       (global islev). Faz 5'te MinHook yamasi guvenli kanitlandi. */
    if (MH_CreateHook(g_createT, hk_D3DCreate9, &g_createO) != MH_OK) {
        Note("[-] Direct3DCreate9 hook olusturulamadi"); return false;
    }
    if (MH_EnableHook(g_createT) != MH_OK) {
        Note("[-] Direct3DCreate9 hook aktiflestirilemedi"); return false;
    }

    /* DX9Ex: oyun Direct3DCreate9'u hic cagiriyor olabilir - ikinci halka. */
    g_createExT = (void*)GetProcAddress(d3d9, "Direct3DCreate9Ex");
    if (g_createExT) {
        if (MH_CreateHook(g_createExT, hk_D3DCreate9Ex, &g_createExO) == MH_OK &&
            MH_EnableHook(g_createExT) == MH_OK) {
            Note("[dx9] 4/4 Direct3DCreate9Ex=%p da hooklandi", g_createExT);
        } else {
            Note("[!] Direct3DCreate9Ex hook kurulamadi (devam edilir)");
            g_createExT = nullptr;
        }
    } else {
        Note("[dx9] Direct3DCreate9Ex export YOK");
    }

    Note("[dx9] hook aktif - oyunun Direct3DCreate9/Ex cagrisi bekleniyor");
    return true;
}

static void cleanup()
{
    if (g_wnd && g_origProc) { SetWindowLongPtrA(g_wnd, GWLP_WNDPROC, (LONG_PTR)g_origProc); g_origProc = nullptr; }
    if (g_createT) MH_DisableHook(g_createT);
    if (g_createExT) MH_DisableHook(g_createExT);

    if (g_imInit) {
        ImGui_ImplDX9_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        g_imInit = false;
    }
    g_dev9 = nullptr;
    g_devHooked = false;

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

    /* RVA stabilite: bir kez denetle, uyusmazsa tarama DURUR (patlar). */
    if (!g_ackVerOk) {
        if (!acknex_ver_check(base)) return;
        g_ackVerOk = true;
    }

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

    Note("[*] worker: DX9 hook hazir, il2 bekleme basladi");

    /* Enjeksiyon SONRASI BIR KEZ: il2_init -> resolve -> g_ready.
       resolve() tick'ten CAGRILMAZ (spec): sadece burada bir kez +
       menudeki "Yeniden coz" butonu.
       GameAssembly login/patch sonrasi gelir -> 60 sn bekle. */
    {
        bool il2ok = false;
        for (int i = 0; i < 120 && !g_unload; i++) {
            if (il2_init()) { il2ok = true; break; }
            Sleep(500);
        }
        if (!il2ok) Note("[-] GameAssembly 60 sn icinde gelmedi (il2_init atlandi)");

        std::lock_guard<std::mutex> lk(g_pm);
        resolve();                       /* stub: offset seti (g_off) */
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
   varsayilan girişi (_DllMainCRTStartup) DllMain'i yalnizca ATTACH /
   DETACH'te cagirir, bu yuzden DllMain hic calismiyordu. PE girişi
   artik kendi entry'miz: reason'u sabitleyip CRT'ye devreder. */
extern "C" BOOL WINAPI _DllMainCRTStartup(HMODULE, DWORD, LPVOID);

extern "C" BOOL WINAPI zula_entry(void* base)
{
    /* Manuel map'te parametre gecersiz gelebilir: WOW64 thread baslangicinda
       [esp+4] yanlis deger (donus adresinin ust yarisi) tasima riski var.
       Modul tabani koddan kendiliginden bulunur - VirtualQuery'nin
       AllocationBase'i image'in tam baslangicidir. */
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery((const void*)&zula_entry, &mbi, sizeof(mbi)) && mbi.AllocationBase)
        base = mbi.AllocationBase;

    dmain_note((HMODULE)base, 0xDEADu);   // teşhis: entry calisti
    return _DllMainCRTStartup((HMODULE)base, DLL_PROCESS_ATTACH, NULL);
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