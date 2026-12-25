/* ============================================================
   shinput.cpp - x86 "dinput8.dll" proxy (oyun klasorune konur)
   Oyun DirectInput8 ile fare okudugu icin LL hook/raw input oyunu
   durduramiyor. Bu proxy:
     - menu KAPALI: sistem dinput8'ine tamamen seffaf,
     - menu ACIK : IDirectInputDevice8::GetDeviceState/GetDeviceData
       sonucunu sifirlar (oyun girdi gormez) ve gercek fare
       deltalarini shared memory ile overlay'e verir.
   Odak calinmaz, BlockInput kullanilmaz, SetCursorPos yok.

   NOT: GERCEK nesnelerin vtable'i DEGISTIRILMEZ (DirectInput bunu
   reddediyor / cokuyor). Kendi COM sarmalayici nesnelerimiz doner:
     DI8Wrap  -> IDirectInput8A  (11 metot)
     DevWrap  -> IDirectInputDevice8A (32 metot)
   Tum metotlar gercek nesneye forward edilir; yalnizca
   GetDeviceState(9) ve GetDeviceData(10) menude sifirlama yapar.

   Derleme: x86 (vcvars32) -> build\shinput\dinput8.dll
   ============================================================ */
#define WIN32_LEAN_AND_MEAN
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <cstdio>
#include <cstring>
#include "input_shm.h"

typedef HRESULT (WINAPI *PFN_DI8C)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);

/* load_real'den once referans veriliyor (ileri bildirim) */
extern "C" HRESULT WINAPI DirectInput8Create(HINSTANCE, DWORD, REFIID,
                                             LPVOID*, LPUNKNOWN);

/* ---------- tani logu ---------- */
static void shlog(const char* s)
{
    FILE* f = fopen("C:\\zula\\shinput.log", "a");
    if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(f, "[%02d:%02d:%02d] %s\n", t.wHour, t.wMinute, t.wSecond, s);
    fclose(f);
}

/* ---------- sistem dinput8 ---------- */
static HMODULE g_real = NULL;
static PFN_DI8C g_realDI8C = NULL;
/* STUB modunda EAT yamasi oncesi orijinal adres. Proxy build'de
   kullanilmaz (bos kalir). */
static PFN_DI8C g_origDI8C = NULL;
static HMODULE load_real()
{
    if (g_real) return g_real;
    wchar_t path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (!n || n + 16 >= MAX_PATH) return NULL;
    lstrcatW(path, L"\\dinput8.dll");
    g_real = LoadLibraryW(path);
    if (g_real) {
        g_realDI8C = (PFN_DI8C)GetProcAddress(g_real, "DirectInput8Create");
        /* EAT yamamiz aktifken GetProcAddress BIZI dondurur - ozyineleme
           olmamasi icin orijinal adrese cevir */
        if (g_realDI8C == (PFN_DI8C)&DirectInput8Create && g_origDI8C)
            g_realDI8C = g_origDI8C;
        shlog("[dd] sistem dinput8.dll yuklendi");
    } else {
        shlog("[dd] sistem dinput8.dll YUKLENEMEDI");
    }
    return g_real;
}

/* ---------- shared memory ---------- */
static HANDLE  g_map = NULL;
static ZinShm* g_shm = NULL;
static DWORD   g_lastTry = 0;
static volatile LONG g_zeroN = 0;   /* FAZ H: DI fare state sifirlama sayaci */

static void shm_try()
{
    if (g_shm) return;
    const DWORD now = GetTickCount();
    if (g_lastTry && (now - g_lastTry) < 1000) return;
    g_lastTry = now;
    HANDLE h = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, ZIN_NAME);
    if (!h) return;
    void* p = MapViewOfFile(h, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(ZinShm));
    if (!p) { CloseHandle(h); return; }
    ZinShm* s = (ZinShm*)p;
    if (s->magic != ZIN_MAGIC) { UnmapViewOfFile(p); CloseHandle(h); return; }
    g_map = h;
    g_shm = s;
    s->shim_ver = 1;
    shlog("shared memory baglandi (proxy aktif)");
}

static bool blocking()
{
    shm_try();
    if (!g_shm) return false;
    if (g_shm->magic != ZIN_MAGIC) return false;
    if (!g_shm->menu_open) return false;
    if ((DWORD)(GetTickCount() - g_shm->hb) > 1500) return false;
    return true;
}

static bool blocking_logged()
{
    const bool b = blocking();
    static bool was = false;
    if (b != was) {
        was = b;
        if (b) {
            InterlockedExchange(&g_zeroN, 0);
            shlog("menu blok AKTIF - oyun fare/klavye girdisi SIFIRLANDI");
        } else {
            char b[160];
            snprintf(b, sizeof(b),
                     "menu blok birakildi - oyun normale dondu "
                     "(DI state sifirlama=%lu)", (unsigned long)g_zeroN);
            shlog(b);
        }
    }
    return b;
}

/* FAZ H: DIMOUSESTATE/DIMOUSESTATE2 (eksen + rgbButtons) veya buffered
   DIDEVICEOBJECTDATA paketlerinin TAMAMI sifirlanir; sayac kanittir. */
static void zero_di(void* p, size_t n)
{
    if (p && n) ZeroMemory(p, n);
    InterlockedIncrement(&g_zeroN);
}

static void publish(LONG dx, LONG dy, LONG wheel)
{
    if (!g_shm) return;
    if (dx)    InterlockedExchangeAdd((volatile LONG*)&g_shm->dx, dx);
    if (dy)    InterlockedExchangeAdd((volatile LONG*)&g_shm->dy, dy);
    if (wheel) InterlockedExchangeAdd((volatile LONG*)&g_shm->wheel, wheel);
    g_shm->shim_dx = dx;
    g_shm->shim_dy = dy;
    g_shm->shim_tick = GetTickCount();
    InterlockedIncrement((volatile LONG*)&g_shm->shim_seen);
}

/* ============================================================
   IDirectInputDevice8A sarmalayici (32 metot)
   ============================================================ */
struct DevWrap {
    void** vt;                    /* ILK ALAN: COM vtable */
    IDirectInputDevice8A* real;
    LONG ref;
    int  kind;                    /* 0 bilinmiyor, 1 fare, 2 klavye, 3 diger */
};

#define DEV(s) ((DevWrap*)(s))

static HRESULT WINAPI d_QueryInterface(IDirectInputDevice8A*, REFIID, void**);
static ULONG   WINAPI d_AddRef(IDirectInputDevice8A*);
static ULONG   WINAPI d_Release(IDirectInputDevice8A*);
static HRESULT WINAPI d_GetCapabilities(IDirectInputDevice8A*, LPDIDEVCAPS);
static HRESULT WINAPI d_EnumObjects(IDirectInputDevice8A*, LPDIENUMDEVICEOBJECTSCALLBACKA, LPVOID, DWORD);
static HRESULT WINAPI d_GetProperty(IDirectInputDevice8A*, REFGUID, LPDIPROPHEADER);
static HRESULT WINAPI d_SetProperty(IDirectInputDevice8A*, REFGUID, LPCDIPROPHEADER);
static HRESULT WINAPI d_Acquire(IDirectInputDevice8A*);
static HRESULT WINAPI d_Unacquire(IDirectInputDevice8A*);
static HRESULT WINAPI d_GetDeviceState(IDirectInputDevice8A*, DWORD, LPVOID);
static HRESULT WINAPI d_GetDeviceData(IDirectInputDevice8A*, DWORD, LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);
static HRESULT WINAPI d_SetDataFormat(IDirectInputDevice8A*, LPCDIDATAFORMAT);
static HRESULT WINAPI d_SetEventNotification(IDirectInputDevice8A*, HANDLE);
static HRESULT WINAPI d_SetCooperativeLevel(IDirectInputDevice8A*, HWND, DWORD);
static HRESULT WINAPI d_GetObjectInfo(IDirectInputDevice8A*, LPDIDEVICEOBJECTINSTANCEA, DWORD, DWORD);
static HRESULT WINAPI d_GetDeviceInfo(IDirectInputDevice8A*, LPDIDEVICEINSTANCEA);
static HRESULT WINAPI d_RunControlPanel(IDirectInputDevice8A*, HWND, DWORD);
static HRESULT WINAPI d_Initialize(IDirectInputDevice8A*, HINSTANCE, DWORD, REFGUID);
static HRESULT WINAPI d_CreateEffect(IDirectInputDevice8A*, REFGUID, LPCDIEFFECT, LPDIRECTINPUTEFFECT*, LPUNKNOWN);
static HRESULT WINAPI d_EnumEffects(IDirectInputDevice8A*, LPDIENUMEFFECTSCALLBACKA, LPVOID, DWORD);
static HRESULT WINAPI d_GetEffectInfo(IDirectInputDevice8A*, LPDIEFFECTINFOA, REFGUID);
static HRESULT WINAPI d_GetForceFeedbackState(IDirectInputDevice8A*, LPDWORD);
static HRESULT WINAPI d_SendForceFeedbackCommand(IDirectInputDevice8A*, DWORD);
static HRESULT WINAPI d_EnumCreatedEffectObjects(IDirectInputDevice8A*, LPDIENUMCREATEDEFFECTOBJECTSCALLBACK, LPVOID, DWORD);
static HRESULT WINAPI d_Escape(IDirectInputDevice8A*, LPDIEFFESCAPE);
static HRESULT WINAPI d_Poll(IDirectInputDevice8A*);
static HRESULT WINAPI d_SendDeviceData(IDirectInputDevice8A*, DWORD, LPCDIDEVICEOBJECTDATA, LPDWORD, DWORD);
static HRESULT WINAPI d_EnumEffectsInFile(IDirectInputDevice8A*, LPCSTR, LPDIENUMEFFECTSINFILECALLBACK, LPVOID, DWORD);
static HRESULT WINAPI d_WriteEffectToFile(IDirectInputDevice8A*, LPCSTR, DWORD, LPDIFILEEFFECT, DWORD);
static HRESULT WINAPI d_BuildActionMap(IDirectInputDevice8A*, LPDIACTIONFORMATA, LPCSTR, DWORD);
static HRESULT WINAPI d_SetActionMap(IDirectInputDevice8A*, LPDIACTIONFORMATA, LPCSTR, DWORD);
static HRESULT WINAPI d_GetImageInfo(IDirectInputDevice8A*, LPDIDEVICEIMAGEINFOHEADERA);

static void* g_devvt[32] = {
    (void*)d_QueryInterface, (void*)d_AddRef, (void*)d_Release,
    (void*)d_GetCapabilities, (void*)d_EnumObjects, (void*)d_GetProperty,
    (void*)d_SetProperty, (void*)d_Acquire, (void*)d_Unacquire,
    (void*)d_GetDeviceState, (void*)d_GetDeviceData, (void*)d_SetDataFormat,
    (void*)d_SetEventNotification, (void*)d_SetCooperativeLevel,
    (void*)d_GetObjectInfo, (void*)d_GetDeviceInfo, (void*)d_RunControlPanel,
    (void*)d_Initialize, (void*)d_CreateEffect, (void*)d_EnumEffects,
    (void*)d_GetEffectInfo, (void*)d_GetForceFeedbackState,
    (void*)d_SendForceFeedbackCommand, (void*)d_EnumCreatedEffectObjects,
    (void*)d_Escape, (void*)d_Poll, (void*)d_SendDeviceData,
    (void*)d_EnumEffectsInFile, (void*)d_WriteEffectToFile,
    (void*)d_BuildActionMap, (void*)d_SetActionMap, (void*)d_GetImageInfo
};

static HRESULT WINAPI d_QueryInterface(IDirectInputDevice8A* s, REFIID riid, void** out)
{
    if (!out) return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_IDirectInputDevice8A) ||
        IsEqualIID(riid, IID_IDirectInputDevice8W)) {
        *out = s;
        d_AddRef(s);
        return S_OK;
    }
    return DEV(s)->real->QueryInterface(riid, out);
}
static ULONG WINAPI d_AddRef(IDirectInputDevice8A* s)
{
    return (ULONG)InterlockedIncrement(&DEV(s)->ref);
}
static ULONG WINAPI d_Release(IDirectInputDevice8A* s)
{
    DevWrap* w = DEV(s);
    LONG n = InterlockedDecrement(&w->ref);
    if (n == 0) {
        if (w->real) w->real->Release();
        memset(w, 0, sizeof(*w));
        HeapFree(GetProcessHeap(), 0, w);
    }
    return (ULONG)n;
}

static HRESULT WINAPI d_GetCapabilities(IDirectInputDevice8A* s, LPDIDEVCAPS c)
{ return DEV(s)->real->GetCapabilities(c); }
static HRESULT WINAPI d_EnumObjects(IDirectInputDevice8A* s, LPDIENUMDEVICEOBJECTSCALLBACKA cb, LPVOID r, DWORD f)
{ return DEV(s)->real->EnumObjects(cb, r, f); }
static HRESULT WINAPI d_GetProperty(IDirectInputDevice8A* s, REFGUID g, LPDIPROPHEADER p)
{ return DEV(s)->real->GetProperty(g, p); }
static HRESULT WINAPI d_SetProperty(IDirectInputDevice8A* s, REFGUID g, LPCDIPROPHEADER p)
{ return DEV(s)->real->SetProperty(g, p); }
static HRESULT WINAPI d_Acquire(IDirectInputDevice8A* s)
{ return DEV(s)->real->Acquire(); }
static HRESULT WINAPI d_Unacquire(IDirectInputDevice8A* s)
{ return DEV(s)->real->Unacquire(); }

static HRESULT WINAPI d_GetDeviceState(IDirectInputDevice8A* s, DWORD cb, LPVOID data)
{
    DevWrap* w = DEV(s);
    HRESULT hr = w->real->GetDeviceState(cb, data);
    if (SUCCEEDED(hr) && data && cb) {
        if (w->kind == 0) {
            if (cb == 256)                                              w->kind = 2;
            else if (cb == sizeof(DIMOUSESTATE) || cb == sizeof(DIMOUSESTATE2))
                                                                        w->kind = 1;
            else                                                        w->kind = 3;
        }
        if (blocking_logged()) {
            if (w->kind == 1 && cb >= 12) {
                /* DIMOUSESTATE ve DIMOUSESTATE2 ilk 3 alanda ayni */
                DIMOUSESTATE2* m = (DIMOUSESTATE2*)data;
                publish((LONG)m->lX, (LONG)m->lY, (LONG)m->lZ);
            }
            zero_di(data, cb);                    /* oyun: ne hareket ne tik */
        }
    }
    return hr;
}

static HRESULT WINAPI d_GetDeviceData(IDirectInputDevice8A* s, DWORD cbObj,
                                      LPDIDEVICEOBJECTDATA d, LPDWORD n, DWORD flags)
{
    DevWrap* w = DEV(s);
    HRESULT hr = w->real->GetDeviceData(cbObj, d, n, flags);
    if (SUCCEEDED(hr) && d && n && *n &&
        cbObj >= sizeof(DIDEVICEOBJECTDATA) && blocking_logged()) {
        if (w->kind == 1) {
            LONG dx = 0, dy = 0, wh = 0;
            for (DWORD i = 0; i < *n; i++) {
                switch (d[i].dwOfs) {
                case 0: dx += (LONG)(int)d[i].dwData; break;   /* DIMOFS_X */
                case 4: dy += (LONG)(int)d[i].dwData; break;   /* DIMOFS_Y */
                case 8: wh += (LONG)(int)d[i].dwData; break;   /* DIMOFS_Z */
                default: break;
                }
            }
            publish(dx, dy, wh);
        }
        zero_di(d, (size_t)cbObj * (*n));
    }
    return hr;
}

static HRESULT WINAPI d_SetDataFormat(IDirectInputDevice8A* s, LPCDIDATAFORMAT f)
{ return DEV(s)->real->SetDataFormat(f); }
static HRESULT WINAPI d_SetEventNotification(IDirectInputDevice8A* s, HANDLE h)
{ return DEV(s)->real->SetEventNotification(h); }
static HRESULT WINAPI d_SetCooperativeLevel(IDirectInputDevice8A* s, HWND h, DWORD f)
{ return DEV(s)->real->SetCooperativeLevel(h, f); }
static HRESULT WINAPI d_GetObjectInfo(IDirectInputDevice8A* s, LPDIDEVICEOBJECTINSTANCEA i, DWORD o, DWORD f)
{ return DEV(s)->real->GetObjectInfo(i, o, f); }
static HRESULT WINAPI d_GetDeviceInfo(IDirectInputDevice8A* s, LPDIDEVICEINSTANCEA i)
{ return DEV(s)->real->GetDeviceInfo(i); }
static HRESULT WINAPI d_RunControlPanel(IDirectInputDevice8A* s, HWND h, DWORD f)
{ return DEV(s)->real->RunControlPanel(h, f); }
static HRESULT WINAPI d_Initialize(IDirectInputDevice8A* s, HINSTANCE hi, DWORD v, REFGUID g)
{ return DEV(s)->real->Initialize(hi, v, g); }
static HRESULT WINAPI d_CreateEffect(IDirectInputDevice8A* s, REFGUID g, LPCDIEFFECT e, LPDIRECTINPUTEFFECT* o, LPUNKNOWN u)
{ return DEV(s)->real->CreateEffect(g, e, o, u); }
static HRESULT WINAPI d_EnumEffects(IDirectInputDevice8A* s, LPDIENUMEFFECTSCALLBACKA cb, LPVOID r, DWORD f)
{ return DEV(s)->real->EnumEffects(cb, r, f); }
static HRESULT WINAPI d_GetEffectInfo(IDirectInputDevice8A* s, LPDIEFFECTINFOA i, REFGUID g)
{ return DEV(s)->real->GetEffectInfo(i, g); }
static HRESULT WINAPI d_GetForceFeedbackState(IDirectInputDevice8A* s, LPDWORD o)
{ return DEV(s)->real->GetForceFeedbackState(o); }
static HRESULT WINAPI d_SendForceFeedbackCommand(IDirectInputDevice8A* s, DWORD f)
{ return DEV(s)->real->SendForceFeedbackCommand(f); }
static HRESULT WINAPI d_EnumCreatedEffectObjects(IDirectInputDevice8A* s, LPDIENUMCREATEDEFFECTOBJECTSCALLBACK cb, LPVOID r, DWORD f)
{ return DEV(s)->real->EnumCreatedEffectObjects(cb, r, f); }
static HRESULT WINAPI d_Escape(IDirectInputDevice8A* s, LPDIEFFESCAPE e)
{ return DEV(s)->real->Escape(e); }
static HRESULT WINAPI d_Poll(IDirectInputDevice8A* s)
{ return DEV(s)->real->Poll(); }
static HRESULT WINAPI d_SendDeviceData(IDirectInputDevice8A* s, DWORD cb, LPCDIDEVICEOBJECTDATA d, LPDWORD n, DWORD f)
{ return DEV(s)->real->SendDeviceData(cb, d, n, f); }
static HRESULT WINAPI d_EnumEffectsInFile(IDirectInputDevice8A* s, LPCSTR fn, LPDIENUMEFFECTSINFILECALLBACK cb, LPVOID r, DWORD f)
{ return DEV(s)->real->EnumEffectsInFile(fn, cb, r, f); }
static HRESULT WINAPI d_WriteEffectToFile(IDirectInputDevice8A* s, LPCSTR fn, DWORD n, LPDIFILEEFFECT e, DWORD f)
{ return DEV(s)->real->WriteEffectToFile(fn, n, e, f); }
static HRESULT WINAPI d_BuildActionMap(IDirectInputDevice8A* s, LPDIACTIONFORMATA a, LPCSTR u, DWORD f)
{ return DEV(s)->real->BuildActionMap(a, u, f); }
static HRESULT WINAPI d_SetActionMap(IDirectInputDevice8A* s, LPDIACTIONFORMATA a, LPCSTR u, DWORD f)
{ return DEV(s)->real->SetActionMap(a, u, f); }
static HRESULT WINAPI d_GetImageInfo(IDirectInputDevice8A* s, LPDIDEVICEIMAGEINFOHEADERA i)
{ return DEV(s)->real->GetImageInfo(i); }

/* cihazi sar: gercek nesne korunur, disariya sarmalayici verilir */
static IDirectInputDevice8A* wrap_dev(IDirectInputDevice8A* real, REFGUID g)
{
    if (!real) return NULL;
    DevWrap* w = (DevWrap*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(DevWrap));
    if (!w) return real;                     /* fallback: gercek cihaz */
    w->vt   = g_devvt;
    w->real = real;
    w->ref  = 1;
    if (IsEqualGUID(g, GUID_SysMouse))         w->kind = 1;
    else if (IsEqualGUID(g, GUID_SysKeyboard)) w->kind = 2;
    else                                       w->kind = 3;
    return (IDirectInputDevice8A*)w;
}

/* ============================================================
   IDirectInput8A sarmalayici (11 metot)
   ============================================================ */
struct DI8Wrap {
    void** vt;                    /* ILK ALAN: COM vtable */
    IDirectInput8A* real;
    LONG ref;
};
#define DI8(s) ((DI8Wrap*)(s))

static HRESULT WINAPI w_QueryInterface(IDirectInput8A*, REFIID, void**);
static ULONG   WINAPI w_AddRef(IDirectInput8A*);
static ULONG   WINAPI w_Release(IDirectInput8A*);
static HRESULT WINAPI w_CreateDevice(IDirectInput8A*, REFGUID, LPDIRECTINPUTDEVICE8A*, LPUNKNOWN);
static HRESULT WINAPI w_EnumDevices(IDirectInput8A*, DWORD, LPDIENUMDEVICESCALLBACKA, LPVOID, DWORD);
static HRESULT WINAPI w_GetDeviceStatus(IDirectInput8A*, REFGUID);
static HRESULT WINAPI w_RunControlPanel(IDirectInput8A*, HWND, DWORD);
static HRESULT WINAPI w_Initialize(IDirectInput8A*, HINSTANCE, DWORD);
static HRESULT WINAPI w_FindDevice(IDirectInput8A*, REFGUID, LPCSTR, LPGUID);
static HRESULT WINAPI w_EnumDevicesBySemantics(IDirectInput8A*, LPCSTR, LPDIACTIONFORMATA,
                                               LPDIENUMDEVICESBYSEMANTICSCBA, LPVOID, DWORD);
static HRESULT WINAPI w_ConfigureDevices(IDirectInput8A*, LPDICONFIGUREDEVICESCALLBACK,
                                         LPDICONFIGUREDEVICESPARAMSA, DWORD, LPVOID);

static void* g_di8vt[11] = {
    (void*)w_QueryInterface, (void*)w_AddRef, (void*)w_Release,
    (void*)w_CreateDevice, (void*)w_EnumDevices, (void*)w_GetDeviceStatus,
    (void*)w_RunControlPanel, (void*)w_Initialize, (void*)w_FindDevice,
    (void*)w_EnumDevicesBySemantics, (void*)w_ConfigureDevices
};

static HRESULT WINAPI w_QueryInterface(IDirectInput8A* s, REFIID riid, void** out)
{
    if (!out) return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_IDirectInput8A) ||
        IsEqualIID(riid, IID_IDirectInput8W)) {
        *out = s;
        w_AddRef(s);
        return S_OK;
    }
    return DI8(s)->real->QueryInterface(riid, out);
}
static ULONG WINAPI w_AddRef(IDirectInput8A* s)
{
    return (ULONG)InterlockedIncrement(&DI8(s)->ref);
}
static ULONG WINAPI w_Release(IDirectInput8A* s)
{
    DI8Wrap* w = DI8(s);
    LONG n = InterlockedDecrement(&w->ref);
    if (n == 0) {
        if (w->real) w->real->Release();
        memset(w, 0, sizeof(*w));
        HeapFree(GetProcessHeap(), 0, w);
    }
    return (ULONG)n;
}

static HRESULT WINAPI w_CreateDevice(IDirectInput8A* s, REFGUID g,
                                     LPDIRECTINPUTDEVICE8A* out, LPUNKNOWN outer)
{
    DI8Wrap* w = DI8(s);
    HRESULT hr = w->real->CreateDevice(g, out, outer);
    char b[128];
    sprintf(b, "CreateDevice hr=0x%08lX dev=%p", (unsigned long)hr,
            (out && *out) ? (void*)*out : NULL);
    shlog(b);
    if (SUCCEEDED(hr) && out && *out) *out = wrap_dev(*out, g);
    return hr;
}

static HRESULT WINAPI w_EnumDevices(IDirectInput8A* s, DWORD t,
                                    LPDIENUMDEVICESCALLBACKA cb, LPVOID r, DWORD f)
{ return DI8(s)->real->EnumDevices(t, cb, r, f); }
static HRESULT WINAPI w_GetDeviceStatus(IDirectInput8A* s, REFGUID g)
{ return DI8(s)->real->GetDeviceStatus(g); }
static HRESULT WINAPI w_RunControlPanel(IDirectInput8A* s, HWND h, DWORD f)
{ return DI8(s)->real->RunControlPanel(h, f); }
static HRESULT WINAPI w_Initialize(IDirectInput8A* s, HINSTANCE hi, DWORD v)
{ return DI8(s)->real->Initialize(hi, v); }
static HRESULT WINAPI w_FindDevice(IDirectInput8A* s, REFGUID g, LPCSTR n, LPGUID o)
{ return DI8(s)->real->FindDevice(g, n, o); }
static HRESULT WINAPI w_EnumDevicesBySemantics(IDirectInput8A* s, LPCSTR u,
        LPDIACTIONFORMATA a, LPDIENUMDEVICESBYSEMANTICSCBA cb, LPVOID r, DWORD f)
{ return DI8(s)->real->EnumDevicesBySemantics(u, a, cb, r, f); }
static HRESULT WINAPI w_ConfigureDevices(IDirectInput8A* s,
        LPDICONFIGUREDEVICESCALLBACK cb, LPDICONFIGUREDEVICESPARAMSA p,
        DWORD f, LPVOID r)
{ return DI8(s)->real->ConfigureDevices(cb, p, f, r); }

/* ---------- ihracatlar ---------- */
extern "C" HRESULT WINAPI DirectInput8Create(HINSTANCE hinst, DWORD ver,
                                             REFIID riid, LPVOID* out,
                                             LPUNKNOWN outer)
{
    load_real();
    if (!g_realDI8C || !out) return E_FAIL;
    {
        static bool once = false;
        if (!once) { once = true; shlog("proxy yuklendi - DirectInput8Create cagrildi"); }
    }
    HRESULT hr = g_realDI8C(hinst, ver, riid, out, outer);
    if (FAILED(hr) || !*out) return hr;

    DI8Wrap* w = (DI8Wrap*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(DI8Wrap));
    if (!w) return hr;                      /* fallback: gercek nesne */
    w->vt   = g_di8vt;
    w->real = (IDirectInput8A*)*out;
    w->ref  = 1;
    *out    = w;
    shlog("IDirectInput8 sarmalandi");
    return hr;
}

extern "C" HRESULT WINAPI DllCanUnloadNow(void)
{
    load_real();
    if (!g_real) return S_FALSE;
    typedef HRESULT (WINAPI *PFN)();
    PFN f = (PFN)GetProcAddress(g_real, "DllCanUnloadNow");
    return f ? f() : S_FALSE;
}

extern "C" HRESULT WINAPI DllGetClassObject(REFCLSID r, REFIID i, LPVOID* p)
{
    load_real();
    if (!g_real) return CLASS_E_CLASSNOTAVAILABLE;
    typedef HRESULT (WINAPI *PFN)(REFCLSID, REFIID, LPVOID*);
    PFN f = (PFN)GetProcAddress(g_real, "DllGetClassObject");
    return f ? f(r, i, p) : CLASS_E_CLASSNOTAVAILABLE;
}

extern "C" HRESULT WINAPI DllRegisterServer(void)
{
    load_real();
    typedef HRESULT (WINAPI *PFN)();
    PFN f = g_real ? (PFN)GetProcAddress(g_real, "DllRegisterServer") : NULL;
    return f ? f() : E_FAIL;
}

extern "C" HRESULT WINAPI DllUnregisterServer(void)
{
    load_real();
    typedef HRESULT (WINAPI *PFN)();
    PFN f = g_real ? (PFN)GetProcAddress(g_real, "DllUnregisterServer") : NULL;
    return f ? f() : E_FAIL;
}

extern "C" LPCDIDATAFORMAT WINAPI GetdfDIJoystick(void)
{
    load_real();
    typedef LPCDIDATAFORMAT (WINAPI *PFN)();
    PFN f = g_real ? (PFN)GetProcAddress(g_real, "GetdfDIJoystick") : NULL;
    return f ? f() : NULL;
}

/* ============================================================
   STUB modu (-DSTUB_INJECT): manual-map ile oyun surecine
   haritalanir. Oyun klasorunde DOSYA BIRAKMAZ. Oyun zaten
   sistem dinput8.dll'yi import eder; biz o importu (IAT) kendi
   DirectInput8Create'imizle degistiririz. Geri kalan her sey
   (sarmalayicilar, menu blok, shm) proxy ile AYNIDIR - overlay
   sozlesmesine dokunulmaz.
   ============================================================ */
#ifdef STUB_INJECT
#include <tlhelp32.h>

/* ============================================================
   Katmanli yakalama. Oyun dinput8'yi STATIK import ETMIYOR
   (acknex.dll uzerinde "DINPUT8.dll" + "DirectInput8Create"
   string'leri var, import descriptor YOK) -> LoadLibrary +
   GetProcAddress ile cozuyor. Eski yalniz-IAT yamasi hicbir
   zaman tetiklenmezdi. Katmanlar:
     L1 dinput8 EAT        -> ihracat adresi bizim fonksiyonumuz
     L2 LoadLibrary IAT    -> dinput8 yuklenince L1 aninda tetiklenir
     L3 GetProcAddress EAT -> isim esitliginde adresimiz doner
     L4 anket thread       -> gec/yuklenmis durumlari toplar
   ============================================================= */
static volatile LONG g_patched = 0;     /* dinput8 IAT girisi */
static volatile LONG g_patchedLogged = 0;
static volatile LONG g_llPatched = 0;   /* LoadLibrary IAT girisi */
static volatile LONG g_llLogged = 0;
static volatile LONG g_eatN = 0;        /* L1 uygulama sayisi */
static volatile LONG g_eatLogged = 0;
static volatile LONG g_gaN = 0;         /* L3 yakalama sayisi */
static volatile LONG g_gaLogged = 0;

/* export tablosunda fname arar; bulursa adresi mine ile degistirir.
   Donus: 0 yok/hata, 1 yazildi, 2 zaten yamali.
   *origOut ilk yazimdan once orijinal adrese doldurulur. */
static int eat_set(HMODULE mod, const char* fname, void* mine,
                   void** origOut)
{
    if (!mod || !fname || !mine) return 0;
    BYTE* base = (BYTE*)mod;
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    IMAGE_DATA_DIRECTORY dir =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dir.VirtualAddress) return 0;
    IMAGE_EXPORT_DIRECTORY* exp =
        (IMAGE_EXPORT_DIRECTORY*)(base + dir.VirtualAddress);
    DWORD* names = (DWORD*)(base + exp->AddressOfNames);
    WORD*  ords  = (WORD*)(base + exp->AddressOfNameOrdinals);
    DWORD* funcs = (DWORD*)(base + exp->AddressOfFunctions);
    for (DWORD i = 0; i < exp->NumberOfNames; i++) {
        const char* n = (const char*)(base + names[i]);
        if (strcmp(n, fname) != 0) continue;
        DWORD idx     = ords[i];
        DWORD rva     = funcs[idx];
        DWORD mineRva = (DWORD)((BYTE*)mine - base);
        if (rva == mineRva) return 2;              /* zaten yamali */
        if (origOut && !*origOut) *origOut = (void*)(base + rva);
        DWORD old = 0;
        if (!VirtualProtect(&funcs[idx], sizeof(DWORD),
                            PAGE_READWRITE, &old))
            return 0;
        funcs[idx] = mineRva;
        VirtualProtect(&funcs[idx], sizeof(DWORD), old, &old);
        return 1;
    }
    return 0;
}

/* L1: dinput8 modulunun DirectInput8Create ihracatini kendimize cevir */
static void eat_dinput(HMODULE d8)
{
    if (!d8) return;
    if (eat_set(d8, "DirectInput8Create", (void*)&DirectInput8Create,
                (void**)&g_origDI8C) == 1)
        InterlockedIncrement(&g_eatN);
}

/* ---- L3: kernelbase!GetProcAddress EAT ---- */
/* L6 (GetAsyncKeyState/GetKeyState) on bildirimleri: L3 erken buna
   bakar, tanimlar dosya sonunda (L6 bolumu). */
typedef SHORT (WINAPI *PFN_GAKS)(int);
typedef SHORT (WINAPI *PFN_GKS)(int);
static PFN_GAKS g_origGAKS = NULL;
static PFN_GKS  g_origGKS  = NULL;
static volatile LONG g_akPatched = 0;
static volatile LONG g_akLogged = 0;
static volatile LONG g_akIatN = 0;
static volatile LONG g_akIatLogged = 0;
static volatile LONG g_akEatLogged = 0;
static bool vk_mouse(int vk);
static SHORT WINAPI h_GetAsyncKeyState(int vk);
static SHORT WINAPI h_GetKeyState(int vk);

typedef FARPROC (WINAPI *PFN_GPA)(HMODULE, LPCSTR);
static PFN_GPA g_gpa = NULL;

static FARPROC WINAPI h_GetProcAddress(HMODULE h, LPCSTR name)
{
    PFN_GPA real = g_gpa;
    if (!real) return NULL;
    FARPROC p = real(h, name);
    if (p && name && (ULONG_PTR)name > 0xFFFF &&
        strcmp(name, "DirectInput8Create") == 0 &&
        p != (FARPROC)&DirectInput8Create) {
        if (!g_origDI8C) g_origDI8C = (PFN_DI8C)p;
        eat_dinput(h);                       /* L1'i de uygula */
        InterlockedIncrement(&g_gaN);
        return (FARPROC)&DirectInput8Create;
    }
    /* L6: dinamik cozumlenen fare tusu sorgulari da bize cevrilsin */
    if (p && name && (ULONG_PTR)name > 0xFFFF &&
        (strcmp(name, "GetAsyncKeyState") == 0 ||
         strcmp(name, "GetKeyState") == 0) &&
        p != (FARPROC)&h_GetAsyncKeyState &&
        p != (FARPROC)&h_GetKeyState) {
        if (strcmp(name, "GetAsyncKeyState") == 0) {
            if (!g_origGAKS) g_origGAKS = (PFN_GAKS)p;
            eat_set(h, "GetAsyncKeyState", (void*)&h_GetAsyncKeyState, NULL);
            InterlockedIncrement(&g_akPatched);
            return (FARPROC)&h_GetAsyncKeyState;
        } else {
            if (!g_origGKS) g_origGKS = (PFN_GKS)p;
            eat_set(h, "GetKeyState", (void*)&h_GetKeyState, NULL);
            InterlockedIncrement(&g_akPatched);
            return (FARPROC)&h_GetKeyState;
        }
    }
    return p;
}

static void hook_getproc()
{
    if (g_gpa) return;
    HMODULE k = GetModuleHandleA("kernelbase.dll");
    if (!k) k = GetModuleHandleA("kernel32.dll");
    if (!k) return;
    FARPROC orig = GetProcAddress(k, "GetProcAddress"); /* henuz orijinal */
    if (!orig) return;
    g_gpa = (PFN_GPA)orig;
    eat_set(k, "GetProcAddress", (void*)&h_GetProcAddress, NULL);
}

/* ---- L2: LoadLibrary* IAT (yalnizca dinput8'u yukleyebilecek
   modullere: zula.exe / acknex.dll) ---- */
typedef HMODULE (WINAPI *PFN_LL)(LPCSTR);
typedef HMODULE (WINAPI *PFN_LLW)(LPCWSTR);
typedef HMODULE (WINAPI *PFN_LLEXA)(HMODULE, LPCSTR, DWORD);
typedef HMODULE (WINAPI *PFN_LLEXW)(HMODULE, LPCWSTR, DWORD);
static PFN_LL    g_llA   = NULL;
static PFN_LLW   g_llW   = NULL;
static PFN_LLEXA g_llExA = NULL;
static PFN_LLEXW g_llExW = NULL;

static HMODULE WINAPI h_LoadLibraryA(LPCSTR n)
{
    HMODULE h = g_llA ? g_llA(n) : NULL;
    if (h) eat_dinput(h);
    return h;
}
static HMODULE WINAPI h_LoadLibraryW(LPCWSTR n)
{
    HMODULE h = g_llW ? g_llW(n) : NULL;
    if (h) eat_dinput(h);
    return h;
}
static HMODULE WINAPI h_LoadLibraryExA(HMODULE m, LPCSTR n, DWORD f)
{
    HMODULE h = g_llExA ? g_llExA(m, n, f) : NULL;
    if (h) eat_dinput(h);
    return h;
}
static HMODULE WINAPI h_LoadLibraryExW(HMODULE m, LPCWSTR n, DWORD f)
{
    HMODULE h = g_llExW ? g_llExW(m, n, f) : NULL;
    if (h) eat_dinput(h);
    return h;
}

static void resolve_ll()
{
    if (g_llA) return;
    HMODULE k = GetModuleHandleA("kernel32.dll");
    if (!k) return;
    g_llA   = (PFN_LL)    GetProcAddress(k, "LoadLibraryA");
    g_llW   = (PFN_LLW)   GetProcAddress(k, "LoadLibraryW");
    g_llExA = (PFN_LLEXA) GetProcAddress(k, "LoadLibraryExA");
    g_llExW = (PFN_LLEXW) GetProcAddress(k, "LoadLibraryExW");
}

/* ---- L5: cihaz vtable yamasi (gec enjeksiyon da yakalar) ----
   Gec enjeksiyonda oyunun DirectInput8Create cozumlemesi coktan
   bitmistir (L1-L3 gec kalir). Sistem dinput8'nin SINIF vtable'ini
   kendi gecici cihazimizla okuyup GetDeviceState(9)/GetDeviceData(10)
   girislerini degistiririz; mevcut VE gelecek tum cihazlar ayni
   vtable'i paylastigi icin zamandan bagimsiz calisir. */
typedef HRESULT (WINAPI *PFN_DGS)(IDirectInputDevice8A*, DWORD, LPVOID);
typedef HRESULT (WINAPI *PFN_DGD)(IDirectInputDevice8A*, DWORD,
                                  LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);
static PFN_DGS g_origDGS = NULL;
static PFN_DGD g_origDGD = NULL;
static volatile LONG g_vtLogged = 0;
static volatile LONG g_vtFailLogged = 0;

static IDirectInputDevice8A* g_seenDev[8];
static int g_seenKind[8];              /* 1 fare, 2 klavye, 3 diger */
static volatile LONG g_seenN = 0;

static void note_kind(IDirectInputDevice8A* s, int kind)
{
    for (int i = 0; i < 8; i++)
        if (g_seenDev[i] == s) { g_seenKind[i] = kind; return; }
    LONG n = InterlockedIncrement(&g_seenN) - 1;
    if (n < 8) { g_seenDev[n] = s; g_seenKind[n] = kind; }
}
static int kind_of(IDirectInputDevice8A* s)
{
    for (int i = 0; i < 8; i++)
        if (g_seenDev[i] == s) return g_seenKind[i];
    return 0;
}

static HRESULT WINAPI v_GetDeviceState(IDirectInputDevice8A* s, DWORD cb,
                                       LPVOID data)
{
    HRESULT hr = g_origDGS ? g_origDGS(s, cb, data) : E_FAIL;
    if (SUCCEEDED(hr) && data && cb) {
        int kind = (cb == 256) ? 2
                 : (cb == sizeof(DIMOUSESTATE) ||
                    cb == sizeof(DIMOUSESTATE2)) ? 1 : 3;
        note_kind(s, kind);
        if (blocking_logged()) {
            if (kind == 1) {
                /* DIMOUSESTATE ve DIMOUSESTATE2 ilk 3 alanda ayni */
                DIMOUSESTATE2* m = (DIMOUSESTATE2*)data;
                publish((LONG)m->lX, (LONG)m->lY, (LONG)m->lZ);
            }
            zero_di(data, cb);                  /* oyun: girdi yok */
        }
    }
    return hr;
}

static HRESULT WINAPI v_GetDeviceData(IDirectInputDevice8A* s, DWORD cbObj,
                                      LPDIDEVICEOBJECTDATA d, LPDWORD n,
                                      DWORD flags)
{
    HRESULT hr = g_origDGD ? g_origDGD(s, cbObj, d, n, flags) : E_FAIL;
    if (SUCCEEDED(hr) && d && n && *n &&
        cbObj >= sizeof(DIDEVICEOBJECTDATA) && blocking_logged()) {
        if (kind_of(s) == 1) {
            LONG dx = 0, dy = 0, wh = 0;
            for (DWORD i = 0; i < *n; i++) {
                switch (d[i].dwOfs) {
                case 0: dx += (LONG)(int)d[i].dwData; break;   /* DIMOFS_X */
                case 4: dy += (LONG)(int)d[i].dwData; break;   /* DIMOFS_Y */
                case 8: wh += (LONG)(int)d[i].dwData; break;   /* DIMOFS_Z */
                default: break;
                }
            }
            publish(dx, dy, wh);
        }
        zero_di(d, (size_t)cbObj * (*n));
    }
    return hr;
}

static void vtable_patch()
{
    if (g_origDGS) return;                    /* zaten yamali */
    if (!g_origDI8C)
        eat_dinput(GetModuleHandleA("dinput8.dll"));
    if (!g_origDI8C || !GetModuleHandleA("dinput8.dll")) {
        /* dinput8 henuz yuklu degil - L1-L3 yakalar; tekrar dene */
        return;
    }
    /* ORIJINAL DirectInput8Create (log kirliligi olmasin diye bizim
       sarmalayicimiz degil) ile kendi gecici nesnelerimizi uretiriz */
    IDirectInput8A* di8 = NULL;
    HRESULT hr = g_origDI8C(GetModuleHandleA(NULL), DIRECTINPUT_VERSION,
                            IID_IDirectInput8A, (void**)&di8, NULL);
    if (FAILED(hr) || !di8) {
        if (!InterlockedCompareExchange(&g_vtFailLogged, 1, 0))
            shlog("[dd] L5: DI8 olusturulamadi - vtable atlandi");
        return;
    }
    IDirectInputDevice8A* dev = NULL;
    hr = di8->CreateDevice(GUID_SysMouse, &dev, NULL);
    if (FAILED(hr) || !dev)
        hr = di8->CreateDevice(GUID_SysKeyboard, &dev, NULL);
    if (FAILED(hr) || !dev) {
        if (!InterlockedCompareExchange(&g_vtFailLogged, 1, 0))
            shlog("[dd] L5: cihaz olusturulamadi - vtable atlandi");
        di8->Release();
        return;
    }
    /* gercek (sarmalanmamis) cihaz = SINIF vtable'i */
    void** dvt = *(void***)dev;
    HMODULE d8 = GetModuleHandleA("dinput8.dll");
    bool inMod = d8 && (BYTE*)dvt >= (BYTE*)d8 &&
                 (BYTE*)dvt < (BYTE*)d8 + 0x400000;
    if (!inMod) {
        if (!InterlockedCompareExchange(&g_vtFailLogged, 1, 0))
            shlog("[dd] L5: vtable dinput8 modulu disinda - atlandi");
    } else {
        DWORD old = 0;
        if (VirtualProtect(&dvt[9], sizeof(void*) * 2,
                           PAGE_READWRITE, &old)) {
            g_origDGS = (PFN_DGS)dvt[9];
            g_origDGD = (PFN_DGD)dvt[10];
            dvt[9]  = (void*)v_GetDeviceState;
            dvt[10] = (void*)v_GetDeviceData;
            VirtualProtect(&dvt[9], sizeof(void*) * 2, old, &old);
            if (!InterlockedCompareExchange(&g_vtLogged, 1, 0))
                shlog("[dd] L5 vtable yamalandi - GetDeviceState/Data");
        } else if (!InterlockedCompareExchange(&g_vtFailLogged, 1, 0)) {
            shlog("[dd] L5: VirtualProtect basarisiz - vtable atlandi");
        }
    }
    dev->Release();
    di8->Release();
}

/* ---- L6: user32!GetAsyncKeyState / GetKeyState ----
   Oyun silah atesini DirectInput disindan bu cagrilardan alir
   (kamera DirectInput'tan doner ama ates buradan gelir). Blok
   acikken oyuna 0 donulur; ORIJINAL adres btn_thread tarafindan
   kullanilir - overlay farkli surec oldugu icin hook'dan etkilenmez.
   Tipler/orijinaller L3 oncesinde ilan edildi (yukari). */

static bool vk_mouse(int vk)
{
    return vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON ||
           vk == VK_XBUTTON1 || vk == VK_XBUTTON2;
}

static SHORT WINAPI h_GetAsyncKeyState(int vk)
{
    if (vk_mouse(vk) && blocking()) return 0;
    return g_origGAKS ? g_origGAKS(vk) : 0;
}

static SHORT WINAPI h_GetKeyState(int vk)
{
    if (vk_mouse(vk) && blocking()) return 0;
    return g_origGKS ? g_origGKS(vk) : 0;
}

/* orijinalleri L3 KURULMADAN once yakala: sonradan kurulan EAT
   yamamiz GetProcAddress'i bize cevirir, orijinali oradan alamayiz */
static void resolve_ak()
{
    HMODULE u = GetModuleHandleA("user32.dll");
    if (!u) return;
    if (!g_origGAKS) {
        FARPROC p = GetProcAddress(u, "GetAsyncKeyState");
        if (p && p != (FARPROC)&h_GetAsyncKeyState) g_origGAKS = (PFN_GAKS)p;
    }
    if (!g_origGKS) {
        FARPROC p = GetProcAddress(u, "GetKeyState");
        if (p && p != (FARPROC)&h_GetKeyState) g_origGKS = (PFN_GKS)p;
    }
}

/* EAT yamasi: sonradan GetProcAddress eden cozumleme yollari da bizi gorsun */
static void eat_user32()
{
    HMODULE u = GetModuleHandleA("user32.dll");
    if (!u) return;
    bool a = eat_set(u, "GetAsyncKeyState", (void*)&h_GetAsyncKeyState, NULL);
    bool b = eat_set(u, "GetKeyState", (void*)&h_GetKeyState, NULL);
    if ((a || b) && !InterlockedCompareExchange(&g_akEatLogged, 1, 0))
        shlog("[dd] L6 EAT yamalandi - user32");
}

/* tek bir modulun import tablosu: dinput8!DirectInput8Create her
   modulde, LoadLibrary* yalnizca allowLL modulde degistirilir */
static void patch_module_iat(HMODULE hm, bool allowLL)
{
    BYTE* base = (BYTE*)hm;
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    IMAGE_DATA_DIRECTORY dir =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return;

    IMAGE_IMPORT_DESCRIPTOR* imp =
        (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress);
    for (; imp->Name; imp++) {
        const char* dll = (const char*)(base + imp->Name);
        bool isDi8 = (_stricmp(dll, "dinput8.dll") == 0);
        bool isU32 = (_stricmp(dll, "user32.dll") == 0);
        if (!isDi8 && !allowLL && !isU32) continue;

        IMAGE_THUNK_DATA* oft = imp->OriginalFirstThunk
            ? (IMAGE_THUNK_DATA*)(base + imp->OriginalFirstThunk) : NULL;
        IMAGE_THUNK_DATA* ft =
            (IMAGE_THUNK_DATA*)(base + imp->FirstThunk);
        if (!oft) continue;            /* isimsiz thunk gecilir */

        for (int i = 0; ft[i].u1.Function; i++) {
            if (IMAGE_SNAP_BY_ORDINAL(oft[i].u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME* ibn =
                (IMAGE_IMPORT_BY_NAME*)(base + oft[i].u1.AddressOfData);
            const char* fn = (const char*)ibn->Name;

            void*  mine    = NULL;
            volatile LONG* counter = NULL;
            if (isDi8 && strcmp(fn, "DirectInput8Create") == 0) {
                mine = (void*)&DirectInput8Create;
                counter = &g_patched;
            } else if (allowLL && strcmp(fn, "LoadLibraryA") == 0) {
                mine = (void*)&h_LoadLibraryA;
                if (!g_llA) g_llA = (PFN_LL)ft[i].u1.Function;
                counter = &g_llPatched;
            } else if (allowLL && strcmp(fn, "LoadLibraryW") == 0) {
                mine = (void*)&h_LoadLibraryW;
                if (!g_llW) g_llW = (PFN_LLW)ft[i].u1.Function;
                counter = &g_llPatched;
            } else if (allowLL && strcmp(fn, "LoadLibraryExA") == 0) {
                mine = (void*)&h_LoadLibraryExA;
                if (!g_llExA) g_llExA = (PFN_LLEXA)ft[i].u1.Function;
                counter = &g_llPatched;
            } else if (allowLL && strcmp(fn, "LoadLibraryExW") == 0) {
                mine = (void*)&h_LoadLibraryExW;
                if (!g_llExW) g_llExW = (PFN_LLEXW)ft[i].u1.Function;
                counter = &g_llPatched;
            } else if (isU32 && strcmp(fn, "GetAsyncKeyState") == 0) {
                if (!g_origGAKS &&
                    (void*)(ULONG_PTR)ft[i].u1.Function != (void*)&h_GetAsyncKeyState)
                    g_origGAKS = (PFN_GAKS)ft[i].u1.Function;
                mine = (void*)&h_GetAsyncKeyState;
                counter = &g_akIatN;
            } else if (isU32 && strcmp(fn, "GetKeyState") == 0) {
                if (!g_origGKS &&
                    (void*)(ULONG_PTR)ft[i].u1.Function != (void*)&h_GetKeyState)
                    g_origGKS = (PFN_GKS)ft[i].u1.Function;
                mine = (void*)&h_GetKeyState;
                counter = &g_akIatN;
            } else continue;

            if ((void*)(ULONG_PTR)ft[i].u1.Function == mine)
                continue;              /* zaten yamali */

            DWORD old = 0;
            if (VirtualProtect(&ft[i].u1.Function, sizeof(ULONG_PTR),
                               PAGE_READWRITE, &old)) {
                ft[i].u1.Function = (ULONG_PTR)mine;
                VirtualProtect(&ft[i].u1.Function, sizeof(ULONG_PTR),
                               old, &old);
                InterlockedIncrement(counter);
            }
        }
    }
}

/* tum yuklu modulleri tara (oyun ana exe + motor dll'leri) */
static void patch_all_iat()
{
    LONG before = g_patched;
    resolve_ll();
    eat_dinput(GetModuleHandleA("dinput8.dll"));   /* L1: erken yukleme */
    eat_user32();                                 /* L6: EAT yolu */
    vtable_patch();                               /* L5: gec yakalama */

    HANDLE snap = CreateToolhelp32Snapshot(
        TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32,
        GetCurrentProcessId());
    if (snap != INVALID_HANDLE_VALUE) {
        MODULEENTRY32 me;
        me.dwSize = sizeof(me);
        if (Module32First(snap, &me)) {
            do {
                /* LoadLibrary yamasi yalnizca dinput8'u yukleyebilecek
                   modullere (AC modullerine DOKUNULMAZ) */
                bool allowLL =
                    _stricmp(me.szModule, "zula.exe") == 0 ||
                    _stricmp(me.szModule, "acknex.dll") == 0;
                patch_module_iat((HMODULE)me.modBaseAddr, allowLL);
            } while (Module32Next(snap, &me));
        }
        CloseHandle(snap);
    } else {
        patch_module_iat(GetModuleHandle(NULL), true);   /* yedek: ana exe */
    }

    if (g_patched > before && !InterlockedCompareExchange(
            &g_patchedLogged, 1, 0)) {
        char b[96];
        sprintf(b, "[dd] IAT yamalandi - DirectInput8Create hooklandi (n=%ld)",
                (long)g_patched);
        shlog(b);
    }
    if (g_eatN > 0 && !InterlockedCompareExchange(&g_eatLogged, 1, 0))
        shlog("[dd] EAT yamalandi - dinput8!DirectInput8Create (L1)");
    if (g_akIatN > 0 && !InterlockedCompareExchange(&g_akIatLogged, 1, 0)) {
        char b[96];
        sprintf(b, "[dd] L6 IAT yamalandi - GetAsyncKeyState/GetKeyState (n=%ld)",
                (long)g_akIatN);
        shlog(b);
    }
    if (g_akPatched > 0 && !InterlockedCompareExchange(&g_akLogged, 1, 0))
        shlog("[dd] L6 GetProcAddress yakalandi (L3)");
    if (g_gaN > 0 && !InterlockedCompareExchange(&g_gaLogged, 1, 0))
        shlog("[dd] GetProcAddress hooklandi (L3)");
    if (g_llPatched > 0 && !InterlockedCompareExchange(&g_llLogged, 1, 0)) {
        char b[96];
        sprintf(b, "[dd] LoadLibrary IAT yamalandi (n=%ld)",
                (long)g_llPatched);
        shlog(b);
    }
}

/* gec modul yuklemeleri icin 30sn boyunca tekrar dene (idempotent) */
static DWORD WINAPI repatch_thread(LPVOID)
{
    for (int i = 0; i < 120; i++) {
        patch_all_iat();
        Sleep(250);
    }
    return 0;
}

/* btn yayinci thread'i: 10 ms'de bir ORIJINAL GetAsyncKeyState ile
   gercek fare tusu durumunu shm'ye yazar. Blok acikken oyun hook'tan
   sifir gorur; overlay (farkli surec) gercegi shm'den okur - menu
   her durumda tiklanabilir kalir. */
static DWORD WINAPI btn_thread(LPVOID)
{
    for (;;) {
        shm_try();                       /* 1 sn throttle'li */
        if (g_shm && g_origGAKS) {
            g_shm->btnL   = (g_origGAKS(VK_LBUTTON) & 0x8000) ? 1 : 0;
            g_shm->btnR   = (g_origGAKS(VK_RBUTTON) & 0x8000) ? 1 : 0;
            g_shm->btnM   = (g_origGAKS(VK_MBUTTON) & 0x8000) ? 1 : 0;
            g_shm->btn_ver = 1;
        }
        Sleep(10);
    }
    return 0;
}

/* hook kurulumu: DllMain'de DEGIL - zula_entry +5sn sonra, loader
   lock disinda calisir (BE ilk snapshot'ini atlatir, thread izi azalir) */
static void stub_start(void)
{
    resolve_ak();                        /* L6 orijinalleri (L3 ONCESI) */
    hook_getproc();                      /* L3 */
    patch_all_iat();                     /* L1 + L2 + L5 + L6 (IAT/EAT) */
    {   /* worker thread'ler DllMain disinda acilir */
        HANDLE t = CreateThread(NULL, 0, repatch_thread, NULL, 0, NULL);
        if (t) CloseHandle(t);
        t = CreateThread(NULL, 0, btn_thread, NULL, 0, NULL);
        if (t) CloseHandle(t);
    }
    shlog("[dd] hooklar kuruldu (gecikmeli +5sn)");
}

/* CTL_CREATE_THREAD tek parametre verir (Parameter=0). Varsayilan PE
   girisi (_DllMainCRTStartup) DllMain'i yalnizca ATTACH/DETACH'te
   cagirir; parametre (reason) cop oldugundan CRT/DllMain hic
   calismazdi. Bu yuzden PE girisi zula_entry: tabanini kendisi
   bulur (VirtualQuery) ve CRT'yi dogru argumanlarla baslatir.
   (old/cheat.cpp ile ayni kalip.) */
extern "C" BOOL WINAPI _DllMainCRTStartup(HMODULE, DWORD, LPVOID);

/* /GS KOK NEDEN DUZELTMESI (crash 0xc0000409 / int 29h):
   zula_entry prologue'u __security_cookie'yu okur (mbi adresi
   alindigi icin /GS devreye girer), ardindan _DllMainCRTStartup ->
   __security_init_cookie ayni cookie'yu yeniden rastgele uretir.
   Epilog kontrolu eski (default) degerle yeni (rastgele) degeri
   karsilastirir -> uyumsuzluk -> __report_gsfailure -> int 29h ->
   oyun hook'lar canlandiktan ~1 sn sonra coker. safebuffers bu
   fonksiyonda GS yigin-kontrolunu kaldirir; cookie daha sonra
   init edildigi icin kontrol olmadan sorun kalmaz. */
extern "C" __declspec(safebuffers) BOOL WINAPI zula_entry(void*)
{
    MEMORY_BASIC_INFORMATION mbi;
    void* base = NULL;
    if (VirtualQuery((const void*)&zula_entry, &mbi, sizeof(mbi)) &&
        mbi.AllocationBase)
        base = mbi.AllocationBase;
    BOOL r = _DllMainCRTStartup((HMODULE)base, DLL_PROCESS_ATTACH, NULL);
    /* "thread'i DllMain'de acma": hook kurulumu ve worker thread'ler
       DllMain'den 5 sn sonra, loader lock disinda baslar. */
    Sleep(5000);
    stub_start();
    return r;
}
#endif /* STUB_INJECT */

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(mod);
#ifdef STUB_INJECT
        /* tani: haritalanma kaniti (yukleme-asimasi olusursa gorunmez).
           Hook isleri stub_start'ta - DllMain'de DEGIL (+5sn). */
        shlog("[dd] stub haritalandi - manual-map DllMain calisti");
#else
        /* tani: DLL'in yuklenip yuklenmedigini kanitla (yukleme
           asamasinda oldurulurse bu satir gorunmez) */
        shlog("[dd] DLL_PROCESS_ATTACH - proxy modulu yuklendi");
#endif
    }
    return TRUE;
}
