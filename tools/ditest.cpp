/* ditest - x86 dinput8 proxy dogrulama (oyun klasorunde calisir).
   1) proxy yukleniyor mu, CreateDevice/GetDeviceState kancasi kuruluyor mu?
   2) ortak bellek "menu acik" iken GetDeviceState sifirlaniyor mu?
*/
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <cstdio>
#include "../src/input_shm.h"

static LRESULT CALLBACK wp(HWND h, UINT m, WPARAM w, LPARAM l)
{ return DefWindowProcW(h, m, w, l); }

int main()
{
    setvbuf(stdout, NULL, _IONBF, 0);
    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = wp;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"ditst";
    RegisterClassExW(&wc);
    HWND hw = CreateWindowExW(0, L"ditst", L"", WS_POPUP, 0, 0, 8, 8, NULL, NULL,
                              wc.hInstance, NULL);

    /* menu acik taklidi icin ortak bellek (overlay yokken) */
    HANDLE hm = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                   0, sizeof(ZinShm), ZIN_NAME);
    ZinShm* sh = NULL;
    if (hm) {
        void* pv = MapViewOfFile(hm, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ZinShm));
        if (pv) {
            sh = (ZinShm*)pv;
            memset(sh, 0, sizeof(ZinShm));
            sh->magic = ZIN_MAGIC;
            sh->ver   = ZIN_VER;
        }
    }
    printf("shm=%s\n", sh ? "hazir" : "YOK");

    IDirectInput8* di = NULL;
    HRESULT hr = DirectInput8Create(GetModuleHandleW(NULL), DIRECTINPUT_VERSION,
                                    IID_IDirectInput8, (void**)&di, NULL);
    printf("DirectInput8Create hr=0x%08lX di=%p\n", (unsigned long)hr, di);
    if (!di) return 1;

    IDirectInputDevice8* kbd = NULL;
    hr = di->CreateDevice(GUID_SysKeyboard, &kbd, NULL);
    printf("CreateDevice(kbd) hr=0x%08lX dev=%p\n", (unsigned long)hr, kbd);
    if (kbd) {
        kbd->SetDataFormat(&c_dfDIKeyboard);
        kbd->SetCooperativeLevel(hw, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
        kbd->Acquire();
        BYTE ks[256];
        memset(ks, 0xAA, sizeof(ks));
        hr = kbd->GetDeviceState(sizeof(ks), ks);
        printf("kbd GetDeviceState hr=0x%08lX [0]=%02X\n",
               (unsigned long)hr, ks[0]);
        kbd->Unacquire();
        kbd->Release();
    }

    IDirectInputDevice8* ms = NULL;
    hr = di->CreateDevice(GUID_SysMouse, &ms, NULL);
    printf("CreateDevice(mouse) hr=0x%08lX dev=%p\n", (unsigned long)hr, ms);
    if (ms) {
        ms->SetDataFormat(&c_dfDIMouse2);
        ms->SetCooperativeLevel(hw, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
        ms->Acquire();

        /* 1) MENU ACIK: state sifirlanmali, shim_seen artmali */
        if (sh) { sh->menu_open = 1; sh->hb = GetTickCount(); }
        int before = sh ? (int)sh->shim_seen : -1;
        DIMOUSESTATE2 st;
        memset(&st, 0x5A, sizeof(st));
        hr = ms->GetDeviceState(sizeof(st), &st);
        int after = sh ? (int)sh->shim_seen : -1;
        printf("MENU ACIK  hr=0x%08lX lX=%ld lY=%ld btn0=%02X shim_seen %d->%d\n",
               (unsigned long)hr, (long)st.lX, (long)st.lY, st.rgbButtons[0],
               before, after);

        /* 2) MENU KAPALI: seffaf gecis, shim_seen ARTMAZ */
        if (sh) { sh->menu_open = 0; sh->hb = GetTickCount(); }
        before = sh ? (int)sh->shim_seen : -1;
        memset(&st, 0x5A, sizeof(st));
        hr = ms->GetDeviceState(sizeof(st), &st);
        after = sh ? (int)sh->shim_seen : -1;
        printf("MENU KAPALI hr=0x%08lX shim_seen %d->%d (artmamali)\n",
               (unsigned long)hr, before, after);

        ms->Unacquire();
        ms->Release();
    }
    di->Release();
    printf("bitti\n");
    return 0;
}
