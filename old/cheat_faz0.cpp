/* ============================================================
   cheat.cpp - INTERNAL MIMARI FAZ 0 KAPISI
   cheat32.dll - oyun surecine enjekte edilir (x86 / WOW64).
   FAZ 0 kurallari:
     - Menu YOK, ImGui YOK, cizim YOK.
     - Sadece: pd3ddev izleme + Present/Reset hook + sayac.
     - 2 sn'de bir ENGINE_VARS + 0xA9C (pd3ddev) oku.
     - pd3ddev != 0 ise vtable'dan slot 17 (Present) ve
       slot 16 (Reset) hedeflerini al, MinHook ile yamala.
     - hk_Present: g_frameCount artir, 120 karede bir Note.
     - hk_Reset: Note + orijinale ilet.
   COM vtable yamalama kurali: slot'un isarettigi .text
   adresini yamala (DoS tablosunu degistirme).
   KAPI (FAZ 0.6): sayac artiyor ve oyun 10 dk yasadi mi?
   ============================================================ */
#define WIN32_LEAN_AND_MEAN
#define DIRECTX_VERSION 0x0900
#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <cstdint>
#include <cstring>

/* MinHook: deps/minhook/include/MinHook.h */
#include "MinHook.h"   /* /I deps/minhook/include ile bulunur */

/* ---- log ---- */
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

/* Note: halkaya da yazilabilir; FAZ 0'da sadece dosyaya */
void Note(const char* fmt, ...)
{
    char b[256];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    cheat_log("%s", b);
}

/* ============================================================
   ENGINE_VARS erişimi (FAZ 0.2)
   acknex.dll tabanini GetModuleHandleA ile al (DLL zaten
   hedef surece yuklenmis olmali - geç enjeksiyon kosulu).
   ENGINE_VARS = base + 0x243578
   pd3ddev    = EV  + 0xA9C  -> IDirect3DDevice9*
   ============================================================ */
static uintptr_t g_acknexBase = 0;
static uintptr_t g_pd3ddev    = 0;      /* IDirect3DDevice9* */
static volatile long g_frameCount = 0;
static bool      g_hooked = false;

static uintptr_t get_pd3ddev(void)
{
    if (!g_acknexBase) {
        HMODULE h = GetModuleHandleA("acknex.dll");
        if (!h) return 0;
        g_acknexBase = (uintptr_t)h;
        cheat_log("[cheat] acknex.dll base=0x%08X", (unsigned)g_acknexBase);
    }
    uintptr_t ev  = g_acknexBase + 0x243578;
    uintptr_t dev = *(volatile uintptr_t*)(ev + 0xA9C);
    return dev;
}

/* ============================================================
   D3D9 Present / Reset hook (FAZ 0.3)
   IDirect3DDevice9 vtable:
     slot 16 = Reset
     slot 17 = Present
   COM vtable kurali: slot'un isarettigi .text adresini yamala.
   ============================================================ */
typedef long (__stdcall *PFN_Present)(void* dev,
    const RECT* src, const RECT* dst, HWND wnd, const RGNDATA* rg);
typedef long (__stdcall *PFN_Reset)(void* dev, void* pp);

static PFN_Present g_origPresent = NULL;
static PFN_Reset   g_origReset   = NULL;

/* FAZ 0.4: sayac artir, 120 karede bir log */
static long __stdcall hk_Present(void* dev,
    const RECT* src, const RECT* dst, HWND wnd, const RGNDATA* rg)
{
    long n = InterlockedIncrement(&g_frameCount);
    if (n % 120 == 0)
        Note("[p] %ld", n);
    return g_origPresent(dev, src, dst, wnd, rg);
}

/* FAZ 0.5: log + orijinal */
static long __stdcall hk_Reset(void* dev, void* pp)
{
    Note("[r] reset frame=%ld", g_frameCount);
    return g_origReset(dev, pp);
}

static bool hook_d3d(uintptr_t pDev)
{
    if (!pDev) return false;
    /* vtable: *(void**)pDev = vtable ptr */
    uintptr_t* vtbl = *(uintptr_t**)pDev;
    if (!vtbl) return false;

    void* fnReset   = (void*)vtbl[16];
    void* fnPresent = (void*)vtbl[17];

    /* MinHook: .text adresini yamala */
    if (MH_CreateHook(fnPresent, (void*)hk_Present, (void**)&g_origPresent) != MH_OK) {
        cheat_log("[cheat] Present hook BASARISIZ");
        return false;
    }
    if (MH_CreateHook(fnReset, (void*)hk_Reset, (void**)&g_origReset) != MH_OK) {
        cheat_log("[cheat] Reset hook BASARISIZ");
        return false;
    }
    if (MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        cheat_log("[cheat] EnableHook BASARISIZ");
        return false;
    }
    cheat_log("[cheat] Present(slot17)=%p Reset(slot16)=%p yamalandi",
              fnPresent, fnReset);
    return true;
}

/* ============================================================
   izleme thread'i (FAZ 0.2 + 0.3)
   2 sn'de bir pd3ddev oku. Null ise bekle.
   Null olmayinca hook yap (bir kez).
   ============================================================ */
static DWORD WINAPI watch_thread(LPVOID)
{
    cheat_log("[cheat] watch_thread basladi");
    for (;;) {
        Sleep(2000);
        uintptr_t dev = get_pd3ddev();
        if (!dev) {
            cheat_log("[cheat] pd3ddev=NULL bekliyor...");
            continue;
        }
        if (g_pd3ddev != dev) {
            cheat_log("[cheat] pd3ddev=0x%08X (degisti)", (unsigned)dev);
            g_pd3ddev = dev;
        }
        if (!g_hooked) {
            g_hooked = hook_d3d(dev);
            if (g_hooked)
                cheat_log("[cheat] FAZ 0 KAPI: hook tamam, sayac basliyor");
        }
    }
    return 0;
}

/* ============================================================
   DllMain
   ============================================================ */
BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID reserved);

/* already_injected korumasi: ayni surece ikinci kez map edilirse
   zula_entry tekrar cagrilir. Named mutex ile tek sefer garantisi.
   Mutex adi surece ozgur: ayni ad iki kez CreateMutex -> ikincide
   GetLastError() == ERROR_ALREADY_EXISTS. */
static bool check_already_injected(void)
{
    HANDLE m = CreateMutexA(NULL, FALSE, "Local\\zula_cheat32_once");
    if (!m) return false;                     /* mutex olusturulamadi -> devam */
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(m);
        cheat_log("[cheat] ALREADY_INJECTED - ikinci map atlandi");
        return true;                          /* zaten var, cik */
    }
    /* ilk kez: mutex handle'i sizdiriyoruz (surec olene kadar acik kalsin) */
    return false;
}

/* zula_entry: RtlCreateUserThread tek arguman gecer (param = HMODULE).
   _DllMainCRTStartup (hinst, reason, reserved) bekler; reason RDX'ten
   gelir ve cop olur -> CRT init calismaz, DllMain yanlis reason ile cagrilir.
   Bu export reason=1 (DLL_PROCESS_ATTACH) garantisi saglar.
   _CRT_INIT ile static CRT /MT baslatilir; DllMain'den once cagrilmali.
   build.bat: /ENTRY:zula_entry ile baglanti. */
extern "C" BOOL WINAPI _CRT_INIT(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpReserved);

extern "C" __declspec(dllexport) DWORD WINAPI zula_entry(LPVOID param)
{
    HMODULE mod = (HMODULE)param;
    _CRT_INIT(mod, DLL_PROCESS_ATTACH, nullptr);  /* /MT CRT baslat */
    BOOL ok = DllMain(mod, DLL_PROCESS_ATTACH, nullptr);
    Note("[cheat] entry mod=%p ok=%d", param, (int)ok);
    if (!ok) return 1;
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hInst);
        cheat_log("[cheat] DLL_PROCESS_ATTACH - FAZ 0 basliyor");

        if (MH_Initialize() != MH_OK) {
            cheat_log("[cheat] MH_Initialize BASARISIZ");
            return TRUE;    /* cokturme - sessiz devam */
        }
        cheat_log("[cheat] MinHook baslatildi");

        HANDLE t = CreateThread(NULL, 0, watch_thread, NULL, 0, NULL);
        if (t) CloseHandle(t);
        else cheat_log("[cheat] watch_thread olusturulamadi");
    }
    else if (reason == DLL_PROCESS_DETACH) {
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        cheat_log("[cheat] DLL_PROCESS_DETACH - hook kaldirildi");
    }
    return TRUE;
}
