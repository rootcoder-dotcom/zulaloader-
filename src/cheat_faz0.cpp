/* ============================================================
   cheat_faz0.cpp - INTERNAL MIMARI FAZ 0 KAPISI
   cheat32.dll - oyun surecine enjekte edilir (x86 / WOW64).

   FAZ 0 kurallari:
     0.1 Menu YOK, ImGui YOK, cizim YOK (sadece yama + sayaç).
     0.2 2 sn'de bir ENGINE_VARS + 0xA9C (pd3ddev) oku; NULL ise bekle.
     0.3 pd3ddev != 0 ise vtable'dan Present(17)/Reset(16) hedeflerini
         al, MinHook ile .text adreslerini yamala (vtable'a DOKUNMA).
     0.4 hk_Present: sayaç artir, 120 karede bir Note("[p] %ld").
     0.5 hk_Reset: Note("[r] reset"), orijinali çağır.
     0.6 CANLI KAPI: hedef aç, maça gir, 9 dk bekle, sonra eşle.
         KAPI: sayaç artıyor ve süreç 10 dk yaşıyor mu? Yaşamıyorsa DUR.

   Not: Tam UI'lı uygulama src\cheat.cpp'de duruyor (sonraki fazlar).
   ============================================================ */
#define WIN32_LEAN_AND_MEAN
#define DIRECTX_VERSION 0x0900
#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <cstdint>
#include <cstring>
#include "MinHook.h"        /* /I deps\minhook\include */
#include "shared_ctl.h"     /* /I src - loader halkasi: frameCount */

/* FAZ A anahtari: 1 = KAPI (arayuz ve girdi izolasyonu KAPALI).
   KAPI gectiginde tek satir: #define FAZ0_ONLY 0 -> yeniden derle.
   0 iken asagidaki wndproc_kur()/imlec_kur()/dinol_kur() devreye girer. */
#define FAZ0_ONLY 0
#ifndef DIRECTINPUT_VERSION
#define DIRECTINPUT_VERSION 0x0800
#endif
#if !FAZ0_ONLY
#include <dinput.h>
#endif

/* ---------------- log ---------------- */
static void cheat_log(const char* fmt, ...)
{
    char b[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    FILE* f = fopen("C:\\zula\\cheat.log", "a");
    if (f) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(f, "[%02d:%02d:%02d] %s\n", t.wHour, t.wMinute, t.wSecond, b);
        fclose(f);
    }
}

void Note(const char* fmt, ...)
{
    char b[256];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    cheat_log("%s", b);
}

/* ---------------- ENGINE_VARS / pd3ddev (0.2) ---------------- */
static uintptr_t g_acknexBase = 0;
static uintptr_t g_pd3ddev    = 0;
static volatile long g_frameCount = 0;   /* 0.4 */
static bool      g_hooked = false;

/* loader<->chest halkasi: frameCount'u gorcunur kilar (KORU alan) */
static Zctl* g_ctlView = nullptr;
static void ctl_open(void)
{
    if (g_ctlView) return;
    HANDLE m = OpenFileMappingW(FILE_MAP_WRITE, FALSE, ZCTL_NAME);
    if (!m) return;
    Zctl* z = (Zctl*)MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, sizeof(Zctl));
    if (z && z->magic == ZCTL_MAGIC && z->ver == ZCTL_VER) {
        z->pid = GetCurrentProcessId();
        InterlockedOr((volatile LONG*)&z->flags, (LONG)ZF_INJECTED);
        g_ctlView = z;
    } else if (z) {
        UnmapViewOfFile(z);
    }
    CloseHandle(m);   /* harita surecte acik kalir */
}

static uintptr_t get_pd3ddev(void)
{
    if (!g_acknexBase) {
        HMODULE h = GetModuleHandleA("acknex.dll");
        if (!h) return 0;
        g_acknexBase = (uintptr_t)h;
        cheat_log("[cheat] acknex.dll base=0x%08X", (unsigned)g_acknexBase);
    }
    uintptr_t ev  = g_acknexBase + 0x251770;      /* ENGINE_VARS (00A4C000) */
    uintptr_t dev = *(volatile uintptr_t*)(ev + 0xA9C); /* pd3ddev */
    return dev;
}

/* ---------------- D3D9 Present/Reset (0.3/0.4/0.5) ---------------- */
typedef long (__stdcall *PFN_Present)(void*, const RECT*, const RECT*, HWND, const RGNDATA*);
typedef long (__stdcall *PFN_Reset)(void*, void*);
static PFN_Present g_origPresent = NULL;
static PFN_Reset   g_origReset   = NULL;

#if !FAZ0_ONLY
static void wndproc_kur(HWND h);
static void imlec_frameA(HWND h);
static void cursor_frameA(HWND h);
#endif

static long __stdcall hk_Present(void* dev, const RECT* src, const RECT* dst,
                                 HWND wnd, const RGNDATA* rg)
{
    long n = InterlockedIncrement(&g_frameCount);
    if (g_ctlView) g_ctlView->frameCount = (uint32_t)n;   /* halkaya yaz */
    if (n % 120 == 0)
        Note("[p] %ld", n);                               /* 0.4 */
#if !FAZ0_ONLY
    wndproc_kur(wnd);
    imlec_frameA(wnd);
    cursor_frameA(wnd);
#endif
    return g_origPresent(dev, src, dst, wnd, rg);
}

static long __stdcall hk_Reset(void* dev, void* pp)
{
    Note("[r] reset");                                    /* 0.5 */
    return g_origReset(dev, pp);
}

static bool hook_d3d(uintptr_t pDev)
{
    if (!pDev) return false;
    uintptr_t* vtbl = *(uintptr_t**)pDev;                  /* vtable cevrilmez */
    if (!vtbl || !vtbl[16] || !vtbl[17]) return false;
    void* fnReset   = (void*)vtbl[16];
    void* fnPresent = (void*)vtbl[17];

    if (MH_CreateHook(fnPresent, (void*)hk_Present, (void**)&g_origPresent) != MH_OK) {
        cheat_log("[cheat] Present .text hook BASARISIZ");
        return false;
    }
    if (MH_CreateHook(fnReset, (void*)hk_Reset, (void**)&g_origReset) != MH_OK) {
        cheat_log("[cheat] Reset .text hook BASARISIZ");
        return false;
    }
    if (MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        cheat_log("[cheat] EnableHook BASARISIZ");
        return false;
    }
    cheat_log("[cheat] Present(slot17)=%p Reset(slot16)=%p yamalandi (vtable cevrilmedi)",
              fnPresent, fnReset);
    return true;
}

/* ---------------- izleme thread'i (0.2 + 0.3) ---------------- */
static DWORD WINAPI watch_thread(LPVOID)
{
    cheat_log("[cheat] watch_thread basladi (2 sn aralik)");
    for (;;) {
        Sleep(2000);
        uintptr_t dev = get_pd3ddev();
        if (!dev) {
            cheat_log("[cheat] pd3ddev=NULL bekliyor...");
            continue;
        }
        if (g_pd3ddev != dev) {
            cheat_log("[cheat] pd3ddev=0x%08X", (unsigned)dev);
            g_pd3ddev = dev;
        }
        if (!g_hooked) {
            g_hooked = hook_d3d(dev);
            if (g_hooked)
                cheat_log("[cheat] FAZ 0 KAPI: hook tamam, sayaç basliyor");
        }
    }
    return 0;
}

/* ============================================================
   FAZ A - girdi ve imlec yalitimi (FAZ0_ONLY=0 iken aktif)
   ============================================================ */
#if !FAZ0_ONLY

static volatile bool g_openA   = false;   /* A.1: yalniz hotkey thread YAZAR */
static volatile bool g_unloadA = false;
static HWND     g_wndA = nullptr;
static WNDPROC  g_origProcA = nullptr;
static bool     g_wndHookedA = false;
static ULONGLONG g_lastToggleA = 0;

/* A.1: 10 ms GetAsyncKeyState, kenar + 120 ms debounce */
static DWORD WINAPI hotkey_threadA(LPVOID)
{
    bool was = false;
    for (;;) {
        if (g_unloadA) return 0;
        bool down = (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
        ULONGLONG now = GetTickCount64();
        if (down && !was && (now - g_lastToggleA) >= 120) {
            g_openA = !g_openA;
            g_lastToggleA = now;
            Note("[hk] %d", g_openA ? 1 : 0);
            if (!g_openA) {                       /* kapanista serbest birak */
                ::ClipCursor(NULL);
                ::SetCursor(::LoadCursorA(NULL, IDC_ARROW));
            }
        }
        was = down;
        Sleep(10);
    }
    return 0;
}

/* A.2: WndProc yutma + WM_SETCURSOR -> TRUE */
static LRESULT __stdcall hk_procA(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (g_openA) {
        switch (msg) {
        case WM_INPUT: case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK:
            return 0;
        case WM_SETCURSOR:
            return TRUE;
        default: break;
        }
    }
    return CallWindowProcW(g_origProcA, h, msg, w, l);
}

static void wndproc_kur(HWND h)
{
    if (!h || g_wndHookedA) return;
    g_wndA = h;
    g_origProcA = (WNDPROC)SetWindowLongPtrA(h, GWLP_WNDPROC, (LONG_PTR)hk_procA);
    g_wndHookedA = (g_origProcA != nullptr);
    Note("[A] WndProc kuruldu hwnd=%p", h);
}

/* A.5: sanal imlec (g_prev/g_vcur). |d|>150 -> 0, biriktir, clamp,
   AddMousePosEvent hook noktasi (arayuz eklendiginde baglanir). */
struct VCur { float x, y; };
static VCur  g_prevA{ 0.f, 0.f }, g_vcurA{ 0.f, 0.f };
static bool  g_vcurInitA = false;
static float clampfA(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}
static void imlec_kur(void)
{
    g_vcurInitA = false;
    Note("[A] sanal imlec sifirlandi");
}
static void imlec_frameA(HWND h)
{
    if (!h || !g_openA) return;
    RECT rc;
    if (!GetClientRect(h, &rc)) return;
    const float cw = (float)(rc.right - rc.left), ch = (float)(rc.bottom - rc.top);
    if (cw <= 0.f || ch <= 0.f) return;
    if (!g_vcurInitA) {
        g_vcurA = g_prevA = VCur{ cw * 0.5f, ch * 0.5f };
        g_vcurInitA = true;
    }
    POINT p;
    if (GetCursorPos(&p) && ScreenToClient(h, &p)) {
        float dx = (float)p.x - g_prevA.x;
        float dy = (float)p.y - g_prevA.y;
        if (dx > 150.f || dx < -150.f || dy > 150.f || dy < -150.f) {
            dx = 0.f; dy = 0.f;                /* merkezleme sirisi */
        }
        g_prevA = VCur{ (float)p.x, (float)p.y };
        g_vcurA.x = clampfA(g_vcurA.x + dx, 0.f, cw);   /* ImClamp */
        g_vcurA.y = clampfA(g_vcurA.y + dy, 0.f, ch);
        /* TODO(UI): io.AddMousePosEvent(g_vcurA.x, g_vcurA.y); NewFrame ONCESI */
    }
}

/* A.3 + A.4 + A.6 */
static void cursor_frameA(HWND h)
{
    /* A.4 nöbetçisi: UI kapaliyken MouseDrawCursor false KALMALI.
       Bu DLL'de ImGui yok; UI katmani bu bayragi okur. */
    static bool s_mouseDrawCursor = false;
    s_mouseDrawCursor = g_openA;
    (void)s_mouseDrawCursor;

    if (!g_openA) return;
    ::SetCursor(NULL);                          /* A.3 */
    if (!h) return;
    RECT rc;
    if (!GetClientRect(h, &rc)) return;
    POINT tl{ rc.left, rc.top }, br{ rc.right, rc.bottom };
    ClientToScreen(h, &tl); ClientToScreen(h, &br);
    RECT scr{ tl.x, tl.y, br.x, br.y };
    ::ClipCursor(&scr);                         /* A.6 */
}

/* A.7: IDirectInputDevice8::GetDeviceState(9) / GetDeviceData(10) */
typedef HRESULT (WINAPI   *PFN_DI8CREATE)(HINSTANCE, DWORD, REFIID, LPVOID*);
typedef HRESULT (__stdcall *PFN_DI8CREATEDEV)(void*, REFGUID, void**, void*);
typedef HRESULT (__stdcall *PFN_DGS)(void*, DWORD, LPVOID);
typedef HRESULT (__stdcall *PFN_DGD)(void*, DWORD, LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);
static PFN_DI8CREATE    g_oDI8Create    = nullptr;
static PFN_DI8CREATEDEV g_oDI8CreateDev = nullptr;
static PFN_DGS          g_oDGS = nullptr;
static PFN_DGD          g_oDGD = nullptr;
static void* g_di8CreateT = nullptr;
static void* g_di8DevCreateT = nullptr;
static void* g_dgsT = nullptr;
static void* g_dgdT = nullptr;
static bool  g_di8DevHooked = false, g_devHookedA = false;

static HRESULT __stdcall hk_GetDeviceStateA(void* self, DWORD cb, LPVOID data)
{
    HRESULT hr = g_oDGS(self, cb, data);
    if (SUCCEEDED(hr) && g_openA && data && cb) {
        if (cb == sizeof(DIMOUSESTATE) || cb == sizeof(DIMOUSESTATE2)) {
            DIMOUSESTATE2* m = (DIMOUSESTATE2*)data;
            m->lX = m->lY = m->lZ = 0;
            for (int i = 0; i < 8; ++i) m->rgbButtons[i] = 0;
        } else if (cb >= 256) {
            memset(data, 0, 256);               /* klavye de oyunu etkilemesin */
        }
    }
    return hr;
}
static HRESULT __stdcall hk_GetDeviceDataA(void* self, DWORD cbObj,
                                           LPDIDEVICEOBJECTDATA d, LPDWORD n, DWORD flags)
{
    HRESULT hr = g_oDGD(self, cbObj, d, n, flags);
    if (SUCCEEDED(hr) && g_openA && d && n && *n && cbObj >= sizeof(DIDEVICEOBJECTDATA)) {
        memset(d, 0, (size_t)cbObj * (*n));      /* tus + eksen olaylari */
        *n = 0;
    }
    return hr;
}
static HRESULT __stdcall hk_DI8CreateDevA(void* self, REFGUID guid, void** out, void* outer)
{
    HRESULT hr = g_oDI8CreateDev(self, guid, out, outer);
    if (SUCCEEDED(hr) && out && *out && !g_devHookedA) {
        void** vt = *(void***)*out;              /* vtable cevrilmez */
        if (vt && vt[9] && vt[10]) {
            if (MH_CreateHook(vt[9],  (LPVOID)hk_GetDeviceStateA, (LPVOID*)&g_oDGS) == MH_OK &&
                MH_CreateHook(vt[10], (LPVOID)hk_GetDeviceDataA,  (LPVOID*)&g_oDGD) == MH_OK) {
                MH_EnableHook(vt[9]); MH_EnableHook(vt[10]);
                g_dgsT = vt[9]; g_dgdT = vt[10];
                g_devHookedA = true;
                Note("[A] DI device slot9/10 .text yamalandi");
            }
        }
    }
    return hr;
}
static HRESULT WINAPI hk_DI8CreateA(HINSTANCE h, DWORD ver, REFIID riid, LPVOID* out)
{
    HRESULT hr = g_oDI8Create(h, ver, riid, out);
    if (SUCCEEDED(hr) && out && *out && !g_di8DevHooked) {
        void** vt = *(void***)*out;              /* IDirectInput8: CreateDevice = slot 3 */
        if (vt && vt[3]) {
            if (MH_CreateHook(vt[3], (LPVOID)hk_DI8CreateDevA,
                              (LPVOID*)&g_oDI8CreateDev) == MH_OK) {
                MH_EnableHook(vt[3]);
                g_di8DevCreateT = vt[3];
                g_di8DevHooked = true;
            }
        }
    }
    return hr;
}
static void dinol_kur(void)
{
    HMODULE m = GetModuleHandleA("dinput8.dll");
    if (!m) { Note("[A] dinput8.dll henuz yok"); return; }
    g_di8CreateT = (void*)GetProcAddress(m, "DirectInput8Create");
    if (!g_di8CreateT) { Note("[A] DirectInput8Create export yok"); return; }
    if (MH_CreateHook(g_di8CreateT, (LPVOID)hk_DI8CreateA,
                      (LPVOID*)&g_oDI8Create) != MH_OK) {
        Note("[A] DI8Create .text hook basarisiz"); return;
    }
    MH_EnableHook(g_di8CreateT);
    Note("[A] DirectInput8Create .text yamalandi");
}
static void dinol_kapat(void)
{
    if (g_dgsT) MH_DisableHook(g_dgsT);
    if (g_dgdT) MH_DisableHook(g_dgdT);
    if (g_di8DevCreateT) MH_DisableHook(g_di8DevCreateT);
    if (g_di8CreateT) MH_DisableHook(g_di8CreateT);
}

#endif /* !FAZ0_ONLY */

/* ---------------- giris ---------------- */
BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID);

extern "C" BOOL WINAPI _CRT_INIT(HINSTANCE, DWORD, LPVOID);

extern "C" __declspec(dllexport) DWORD WINAPI zula_entry(LPVOID param)
{
    HMODULE mod = (HMODULE)param;
    _CRT_INIT(mod, DLL_PROCESS_ATTACH, nullptr);          /* /MT CRT */
    BOOL ok = DllMain(mod, DLL_PROCESS_ATTACH, nullptr);
    Note("[cheat] entry mod=%p ok=%d", param, (int)ok);
    return ok ? 0 : 1;
}

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hInst);
        cheat_log("[cheat] DLL_PROCESS_ATTACH - FAZ 0 basliyor");
        if (MH_Initialize() != MH_OK) {
            cheat_log("[cheat] MH_Initialize BASARISIZ");
            return TRUE;                                  /* sureci_oldurme */
        }
        cheat_log("[cheat] MinHook baslatildi");
        ctl_open();
        HANDLE t = CreateThread(NULL, 0, watch_thread, NULL, 0, NULL);
        if (t) CloseHandle(t);
        else cheat_log("[cheat] watch_thread olusturulamadi");
#if !FAZ0_ONLY
        imlec_kur();
        HANDLE hk = CreateThread(NULL, 0, hotkey_threadA, NULL, 0, NULL);
        if (hk) CloseHandle(hk);
        else cheat_log("[cheat] hotkey_threadA olusturulamadi");
        dinol_kur();
#endif
    } else if (reason == DLL_PROCESS_DETACH) {
#if !FAZ0_ONLY
        g_unloadA = true;
        if (g_wndHookedA && g_wndA && g_origProcA)
            SetWindowLongPtrA(g_wndA, GWLP_WNDPROC, (LONG_PTR)g_origProcA);
        g_wndHookedA = false;
        ::ClipCursor(NULL);
        ::SetCursor(::LoadCursorA(NULL, IDC_ARROW));
        dinol_kapat();
#endif
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        cheat_log("[cheat] DLL_PROCESS_DETACH - hook kaldirildi");
    }
    return TRUE;
}
