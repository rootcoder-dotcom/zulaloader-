/* ============================================================
   overlay.exe - DIS MIMARI (FAZ A + FAZ B + FAZ G/H uygulandi)
   Oyuna DLL GIRMEZ. Ayr surec: surucu IOCTL handle'i + kendi
   seffaf penceresi.

   FAZ 1 (gorunmezlik):
   1a WinMain + SUBSYSTEM:WINDOWS (konsol YOK)
   1b gizli sahip penceresi: 0x0, WS_POPUP, SW_HIDE, hwndParent
   1c WS_EX_TOOLWINDOW|NOACTIVATE|NOREDIRECTIONBITMAP|TOPMOST
       WS_EX_LAYERED YOK (DCOM), WS_EX_APPWINDOW ASLA.
       WS_EX_TRANSPARENT: menu KAPALIYKEN acik (tiklama oyuna gecer),
       menu ACIKKEN kapatilir (tiklama overlay'de kalir) - acilis/
       kapanis toggle'inda degisir, her karede degil. WM_NCHITTEST
       yedegi: kapali HTTRANSPARENT, acik HTCLIENT.
       Tepsi ikonu YOK.
   1d tam istemci alani: GetClientRect+ClientToScreen+SetWindowPos
       (SWP_NOACTIVATE|SWP_SHOWWINDOW, SADECE degisince); GetWindowRect
       geometri icin KULLANILMAZ.
      kenarlik 0, CS_DROPSHADOW kapali. LWA_COLORKEY YOK - zemin DCOM ile saydam
   1e IsIconic -> SW_HIDE; menu acikken hic gizlenmez (gorev 2:
      foreground karsilastirmasi YOK)
   1f sinif "ZulaHelper"; surec adi ZulaHelper.exe (build kopyalar)
   6  --pid N; surucu \\.\zuladrv2 -> GLOBALROOT fallback
   3d oyun kapaninca overlay kendini kapatir.

   FAZ 1/2 (imlec + girdi - GetCursorPos delta):
   A  MouseDrawCursor = false (CreateContext + her kare nobetci); acikken true,
      OS imleci gizlenir -> ekranda TEK imlec.
   9  menu ACIKKEN imlec her karede GetCursorPos (istemci) ile izlenir:
      d = p - g_vcurPrev; |d|>150 ise d=0 (yeniden merkezleme sirisi filtresi);
      g_vcur += d (clamped), g_vcurPrev = p. Kenara 40 px yaklasinca fiziksel
      imlec merkeze alinir (g_vcurPrev = merkez); HER KAREDE SetCursorPos YOK.
      WH_MOUSE_LL hicbir sey YUTMAZ (yutma GetCursorPos'u donduruyordu).
      Dugmeler her karede GetAsyncKeyState. Tekerlek raw/shm'den.
      KAPANIS: MouseDrawCursor=false, g_vcur=0.
  10  tikla-gecir: menu acik WS_EX_TRANSPARENT kaldirilir, kapaliyken
      eklenir (yalnizca acilis/kapanis toggle'inda). WM_NCHITTEST yedegi:
      menu kapali HTTRANSPARENT, menu acik HTCLIENT.
  11  g_vcur menu kapaninca sifirlanir.
  RENDER (DCOM): ImGui (DX11) -> premultiplied swapchain ->
      DirectComposition visual -> compositor. Readback YOK.
   ============================================================ */
#include <Windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cstdarg>

#include "imgui.h"
#include "imgui_internal.h"   /* ImClamp */
#include "imgui_impl_dx11.h"
#include "mem.h"              /* FAZ 4: IOCTL + resolve */
#include "esp.h"              /* FAZ 5: entity tarama + cizim */
#include "shared_ctl.h"       /* ZF_REQ_RESCAN / ZF_REQ_EJECT (UI butonlari) */
#include "input_shm.h"        /* dinput8 proxy <-> overlay girdi izolasyonu */
#include "ui_widgets.h"       /* FAZ 7: gercek ZULA UI v1 (ui_show) */

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dcomp.lib")

#define OVN L"ZulaHelper"        /* 1f: sinif + pencere adi */

static HWND      g_owner = NULL;
static HWND      g_ov    = NULL;
DWORD            g_pid   = 0;      /* ui_theme.h extern (UI pid gosterir) */
static HANDLE    g_game  = NULL;    /* SYNCHRONIZE - kapanis izleme (3d) */
static HANDLE    g_drv   = INVALID_HANDLE_VALUE;  /* 3c: overlay acar */
static bool      g_vis   = false;
static HWND      g_ghwnd = NULL;

/* --- dinput8 proxy ortak bellegi (menu girdi izolasyonu) --- */
static HANDLE    g_shmMap = NULL;
static ZinShm*   g_shm    = NULL;
static bool      g_shmLog = false;

/* --- FAZ A: imlec yalniz katman acikken --- */
volatile bool g_open = false;  /* ui_theme.h extern; hotkey thread YAZAR, frame OKUR */
static volatile bool g_feed = false; /* A: feed_input() SADECE g_feed iken cagrilir */
static ImVec2 g_vcur      = ImVec2(0, 0);
static ImVec2 g_vcurPrev  = ImVec2(0, 0); /* bir onceki kare OS imleci (istemci) */
static bool   g_vcurInit  = false;

/* --- FAZ G/H: katman = HEDEFIN ISTEMCI ALANI --- */
static RECT  g_clip       = { 0, 0, 0, 0 };  /* ekran-istemci dikdortgeni */
static bool  g_clipValid  = false;
static RECT  g_geoLast    = { 0, 0, 0, 0 };  /* son uygulanan dikdortgen */
static bool  g_geoLastOk  = false;
static bool  g_geoHidden  = true;            /* ilk gizleme bir kez yapilir */

/* --- imlec ayrimi (FAZ A) ---
   Menu acikken OS imleci gizlenir (NULL), hareket YUTULMAZ; menu
   imleci GetCursorPos delta ile g_vcurPrev/g_vcur olarak izlenir. */
static volatile LONG g_mdx = 0, g_mdy = 0;
/* TE TANIT (13.12): 5 sn'lik ham delta birikimi + gizli kaynak sayaclari.
   dsum= raw kaynagi ile vcur arasindaki muhasebe; fl= OR birikimi
   (MOUSE_MOVE_INJECTED 0x0010 varsa enjeksiyon demektir); abs= MUTLAK
   (atlanan) hareket sayisi - bir sanal fare cihazi MUTLAK gonderiyorsa
   gorunur. */
static volatile LONG g_mdxSum = 0, g_mdySum = 0;

/* FAZ E: yazilan pan/tilt geri donerse (motor ezerse) ayni karede
   fare deltasini sifirla ki kamera geri kaymasin. */
void aim_feed_revert()
{
    InterlockedExchange(&g_mdx, 0);
    InterlockedExchange(&g_mdy, 0);
    InterlockedExchange(&g_mdxSum, 0);
    InterlockedExchange(&g_mdySum, 0);
}
static volatile LONG g_rawAbs = 0, g_rawMv = 0;
static volatile LONG g_rawFlags = 0;
static volatile LONG g_wheel = 0;     /* raw tekerlek birikimi */
static volatile LONG g_rawN = 0;      /* tani: gelen raw fare paketi */
static volatile LONG g_rawBtnEv = 0;  /* tani: raw dugme olayi */
static volatile LONG g_llBtn = 0;     /* tani: LL hook'tan gecen dugme */

/* --- DCOM: D3D11 + Composition swapchain (readback YOK) --- */
static ID3D11Device*           g_dev11 = NULL;
static ID3D11DeviceContext*    g_ctx11 = NULL;
static IDXGISwapChain1*        g_sc    = NULL;
static ID3D11RenderTargetView* g_rtv   = NULL;
static IDCompositionDevice*    g_dcp   = NULL;  /* DCompositionCreateDevice */
static IDCompositionTarget*    g_tgt   = NULL;  /* CreateTargetForHwnd */
static IDCompositionVisual*    g_dcv   = NULL;  /* CreateVisual -> SetContent */
static int    g_bw = 0, g_bh = 0;             /* backbuffer boyutu */
static ULONGLONG g_tickLast = 0;
static volatile bool g_gpuOff = true;         /* DComp/swapchain birakildi mi */

/* --- log: C:\zula\overlay.log (kanit yolu) --- */
static void ovlog(const char* fmt, ...)
{
    char b[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    FILE* f = fopen("C:\\zula\\overlay.log", "a");
    if (f) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(f, "[%02d:%02d:%02d] %s\n", t.wHour, t.wMinute, t.wSecond, b);
        fclose(f);
    }
}

/* ============================================================
   HANG TANI: asama izleyici (ayri thread + ayri log dosyasi).
   Main thread bir cagrida kilitlenirse hangi asamada oldugunu
   watch.log'a yazar. Surec TAMAMEN donarsa (askiya alinirsa)
   watch.log da durur -> disaridan (anti-cheat/suspend) ayirt edilir.
   ============================================================ */
enum {
    ST_LOOP = 0, ST_FRAME, ST_ESP, ST_IMGUI, ST_RENDER, ST_PRESENT,
    ST_FLUSH, ST_PERF, ST_COUNT
};
static const char* g_stageName[] = {
    "loop", "frame", "esp", "imgui", "render", "present",
    "flush", "perf"
};
static volatile LONG      g_stage     = ST_LOOP;
static volatile ULONGLONG g_stageTick = 0;

static void set_stage(int s)
{
    g_stage     = s;
    g_stageTick = GetTickCount64();
}

static void wlog(const char* fmt, ...)
{
    char b[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    FILE* f = fopen("C:\\zula\\watch.log", "a");
    if (f) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(f, "[%02d:%02d:%02d] %s\n", t.wHour, t.wMinute, t.wSecond, b);
        fclose(f);
    }
}

static DWORD WINAPI stage_watch(LPVOID)
{
    g_stageTick = GetTickCount64();
    wlog("[wd] basladi (500ms, stall esigi 3000ms)");
    ULONGLONG lastBeat = 0, lastStall = 0;
    for (;;) {
        Sleep(500);
        ULONGLONG now = GetTickCount64();
        LONG s = g_stage;
        ULONGLONG dt = now - g_stageTick;
        const char* nm = (s >= 0 && s < ST_COUNT) ? g_stageName[s] : "?";
        if (dt >= 3000 && (now - lastStall) >= 2000) {
            lastStall = now;
            wlog("[stall] stage=%s sure=%llums", nm, (unsigned long long)dt);
        }
        if ((now - lastBeat) >= 5000) {
            lastBeat = now;
            wlog("[wd] canli stage=%s dt=%llums", nm, (unsigned long long)dt);
        }
    }
    return 0;
}

/* ============================================================
   FAZ B: GLOBAL HOTKEY THREAD
   10 ms dongu + mesaj dongusu. TEK tus kaynagi GetAsyncKeyState;
   gelmezse RegisterHotKey(NULL,1,0,VK_INSERT) + WM_HOTKEY yedek.
   WH_KEYBOARD_LL KALDIRILDI (tus kaynagi degil). 120 ms debounce.
   Foreground yalnizca log kaniti icin okunur, karara KATILMAZ.
   ============================================================ */
static volatile bool g_hkPulse = false;   /* yedek: tek karelik WM_HOTKEY */
static HHOOK         g_mlHook  = NULL;    /* fare: tanilik sayac (YUTMAZ) */

/* WH_MOUSE_LL: FAZ 1'den itibaren YUTMA YOK.
   Tikla-gecir WM_NCHITTEST + WS_EX_TRANSPARENT ile yapilir; menu
   imleci GetCursorPos delta ile izlenir - hareket yutulursa GetCursorPos
   degismez ve imlec donardi. Bu hook yalnizca tanilik sayac tutar. */
static LRESULT CALLBACK ll_mouse(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION && g_open && g_vis) {
        switch (wp) {
        case WM_LBUTTONDOWN: case WM_LBUTTONUP:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: {
            LONG n = InterlockedIncrement(&g_llBtn);
            if (n <= 20)
                ovlog("[hook] dugme wp=0x%04X (toplam %ld, yutma YOK)",
                      (unsigned)wp, n);
            break;
        }
        }
    }
    return CallNextHookEx(g_mlHook, code, wp, lp);
}

static void fg_info(char* buf, size_t n);   /* tani: fg pid/sinif */

static DWORD WINAPI hotkey_thread(LPVOID)
{
    g_mlHook = SetWindowsHookExW(WH_MOUSE_LL, ll_mouse,
                                 GetModuleHandleW(NULL), 0);
    BOOL hkOk = RegisterHotKey(NULL, 1, 0, VK_INSERT);   /* B: yedek */
    ovlog("[hk] thread basladi ml=%p hotkey=%d (kaynak=GAKS)",
          g_mlHook, hkOk ? 1 : 0);

    bool was = false;
    WORD lastState = 0;
    ULONGLONG lastEdge = 0, lastAlive = 0;
    for (;;) {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_HOTKEY && m.wParam == 1)
                g_hkPulse = true;
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }

        /* B: TEK tus kaynagi. RegisterHotKey yalnizca GAKS gelmezse devreye girer. */
        bool down = ((GetAsyncKeyState(VK_INSERT) & 0x8000) != 0) || g_hkPulse;
        g_hkPulse = false;

        ULONGLONG now = GetTickCount64();
        if (down && !was && (now - lastEdge) >= 120) {
            lastEdge = now;
            g_open = !g_open;
            esp_fps_reset();
            char fi[160]; fg_info(fi, sizeof(fi));
            ovlog("[hk] INSERT -> %d %s", g_open ? 1 : 0, fi);
            Note("[hk] %d fg=%p prev=%p", (int)g_open,
                 GetForegroundWindow(), GetWindow(g_ov, GW_HWNDPREV));
        }
        was = down;

        if (ctl_take_menu()) {            /* halka istegi de tek kaynakta */
            g_open = !g_open;
            esp_fps_reset();
            char fi[160]; fg_info(fi, sizeof(fi));
            ovlog("[hk] halka -> %d %s", g_open ? 1 : 0, fi);
            Note("[hk] %d fg=%p prev=%p", (int)g_open,
                 GetForegroundWindow(), GetWindow(g_ov, GW_HWNDPREV));
        }

        /* TANI: kaynak durumu degistiginde yaz (oyun odakta tus ulasiyor mu) */
        {
            WORD st = GetAsyncKeyState(VK_INSERT) & 0xFFFF;
            if (st != lastState) {
                ovlog("[hk] state=0x%04X hotkey=%d fg=%p",
                      st, hkOk ? 1 : 0, GetForegroundWindow());
                lastState = st;
            }
        }

        if (now - lastAlive >= 5000) {   /* thread ayakta kaniti + odak/imlec tani */
            lastAlive = now;
            CURSORINFO cii = { sizeof(cii) };
            int curShow = (GetCursorInfo(&cii) && (cii.flags & CURSOR_SHOWING)) ? 1 : 0;
            char fi[160]; fg_info(fi, sizeof(fi));
            ovlog("[hk] yasiyor cur=%d %s", curShow, fi);
        }
        Sleep(10);
    }
    return 0;
}

/* ================= surucu handle (6, 3c) ================= */
static HANDLE drv_open()
{
    const char* paths[2] = {
        "\\\\.\\zuladrv2",
        "\\\\.\\GLOBALROOT\\Device\\zuladrv2",
    };
    for (int i = 0; i < 2; i++) {
        HANDLE h = CreateFileA(paths[i], GENERIC_READ | GENERIC_WRITE,
                               0, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            ovlog("[drv] acildi: %s", paths[i]);
            return h;
        }
        ovlog("[drv] acilamadi: %s err=%lu", paths[i], GetLastError());
    }
    return INVALID_HANDLE_VALUE;
}

/* ================= pid: --pid N | otomatik zula.exe ================= */
static DWORD pid_auto()
{
    DWORD hit = 0;
    int   n = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"zula.exe") == 0) {
                hit = pe.th32ProcessID;
                n++;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return (n == 1) ? hit : 0;
}

/* ================= oyun penceresi ================= */
struct FndCtx { DWORD pid; HWND hit; };
static BOOL CALLBACK fnd_cb(HWND h, LPARAM l)
{
    FndCtx* c = (FndCtx*)l;
    DWORD p = 0;
    GetWindowThreadProcessId(h, &p);
    if (p == c->pid && IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) {
        RECT r;
        if (GetWindowRect(h, &r) && (r.right - r.left) > 200) {
            c->hit = h;
            return FALSE;
        }
    }
    return TRUE;
}
static HWND find_game_wnd(DWORD pid)
{
    FndCtx c = { pid, NULL };
    EnumWindows(fnd_cb, (LPARAM)&c);
    return c.hit;
}

/* ============================================================
   DCOM PIPELINE (DX11 + DirectComposition)
   Backbuffer -> compositor'a DOGRUDAN gider: GetRenderTargetData,
   DIB, BitBlt, UpdateLayeredWindow YOK. Zemin premultiplied
   saydam (0,0,0,0), renk anahtari yok.
   ============================================================ */

/* backbuffer -> render target view */
static bool d3d_rt()
{
    if (g_rtv) { g_rtv->Release(); g_rtv = NULL; }
    ID3D11Texture2D* bb = NULL;
    HRESULT hr = g_sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
    if (FAILED(hr) || !bb) {
        ovlog("[dcm] GetBuffer hatasi=0x%08lX", (unsigned long)hr);
        return false;
    }
    hr = g_dev11->CreateRenderTargetView(bb, NULL, &g_rtv);
    bb->Release();
    if (FAILED(hr)) {
        ovlog("[dcm] CreateRTV hatasi=0x%08lX", (unsigned long)hr);
        return false;
    }
    return true;
}

static void dcomp_shutdown();

/* DComp hedefi + swapchain + RTV. D3D11 cihazi ve ImGui AYAKTA kalir.
   Odak kaybinda bu katman birakilir: oyunun Alt+Tab'ta yaptigi D3D9
   device reset'i bizim composition swapchain'imiz yuzunden basarisiz
   olmasin ("3D Hardware reset failure"). */
static bool dcomp_init(int w, int h)
{
    if (!g_dev11 || !g_ctx11) return false;
    if (w <= 0) w = 1;
    if (h <= 0) h = 1;
    g_gpuOff = true;

    IDXGIDevice* dxgiDev = NULL;
    HRESULT hr = g_dev11->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDev);
    if (FAILED(hr) || !dxgiDev) {
        ovlog("[dcm] IDXGIDevice hatasi=0x%08lX", (unsigned long)hr);
        return false;
    }

    /* --- swapchain: composition, premultiplied, flip sequential --- */
    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.Width            = (UINT)w;
    sd.Height           = (UINT)h;
    sd.Format           = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage      = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount      = 2;
    sd.Scaling          = DXGI_SCALING_STRETCH;
    sd.SwapEffect       = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    sd.AlphaMode        = DXGI_ALPHA_MODE_PREMULTIPLIED;

    IDXGIAdapter* adp = NULL;
    dxgiDev->GetAdapter(&adp);
    IDXGIFactory2* fac = NULL;
    if (adp) { adp->GetParent(__uuidof(IDXGIFactory2), (void**)&fac); adp->Release(); }
    if (!fac) { ovlog("[dcm] IDXGIFactory2 yok"); dxgiDev->Release(); return false; }
    hr = fac->CreateSwapChainForComposition(g_dev11, &sd, NULL, &g_sc);
    fac->Release();
    if (FAILED(hr)) {
        ovlog("[dcm] CreateSwapChainForComposition 0x%08lX", (unsigned long)hr);
        dxgiDev->Release();
        dcomp_shutdown();
        return false;
    }

    /* --- composition device -> target -> visual -> swapchain --- */
    hr = DCompositionCreateDevice(dxgiDev, __uuidof(IDCompositionDevice), (void**)&g_dcp);
    dxgiDev->Release();
    if (FAILED(hr) || !g_dcp) {
        ovlog("[dcm] DCompositionCreateDevice 0x%08lX", (unsigned long)hr);
        dcomp_shutdown();
        return false;
    }
    hr = g_dcp->CreateTargetForHwnd(g_ov, TRUE, &g_tgt);
    if (FAILED(hr)) {
        ovlog("[dcm] CreateTargetForHwnd 0x%08lX", (unsigned long)hr);
        dcomp_shutdown();
        return false;
    }
    hr = g_dcp->CreateVisual(&g_dcv);
    if (FAILED(hr)) {
        ovlog("[dcm] CreateVisual 0x%08lX", (unsigned long)hr);
        dcomp_shutdown();
        return false;
    }
    g_dcv->SetContent(g_sc);
    g_tgt->SetRoot(g_dcv);
    hr = g_dcp->Commit();
    if (FAILED(hr)) {
        ovlog("[dcm] Commit 0x%08lX", (unsigned long)hr);
        dcomp_shutdown();
        return false;
    }

    if (!d3d_rt()) { dcomp_shutdown(); return false; }

    g_bw = w; g_bh = h;
    g_gpuOff = false;
    ovlog("[dcm] %dx%d DComp hazir (flip=SEQ alpha=PREMULT)", w, h);
    return true;
}

/* odak kaybi: yalnizca composition katmanini birak (ImGui durumu korunur) */
static void dcomp_shutdown()
{
    g_gpuOff = true;
    if (!g_dcp && !g_sc) return;
    if (g_rtv) { g_rtv->Release(); g_rtv = NULL; }
    if (g_dcv) { g_dcv->Release(); g_dcv = NULL; }
    if (g_tgt) { g_tgt->Release(); g_tgt = NULL; }
    if (g_dcp) { g_dcp->Release(); g_dcp = NULL; }
    if (g_sc)  { g_sc->Release();  g_sc  = NULL; }
    g_bw = g_bh = 0;
}

static bool d3d_init(int w, int h)
{
    if (!g_dev11) {
        const D3D_FEATURE_LEVEL lvls[] = {
            D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0
        };
        D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_11_0;
        HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL,
                                       D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                       lvls, 3, D3D11_SDK_VERSION,
                                       &g_dev11, &got, &g_ctx11);
        if (FAILED(hr)) {
            ovlog("[dcm] D3D11CreateDevice hatasi=0x%08lX", (unsigned long)hr);
            return false;
        }
        ovlog("[dcm] D3D11 cihazi hazir (fl=%d)", (int)got);
    }

    if (!ImGui::GetCurrentContext()) {
        ImGui::CreateContext();
        if (!ImGui_ImplDX11_Init(g_dev11, g_ctx11)) {
            ovlog("[imgui] DX11 init BASARISIZ");
            return false;
        }
        ui::ui_init();                            /* FAZ 7: font + stil (bir kez) */
        ImGui::GetIO().MouseDrawCursor = false;   /* madde 8: g_open ile yonetilir */
    }

    return dcomp_init(w, h);
}

/* boyut degistimi -> ResizeBuffers + RTV yenile (ImGui ayakta kalir) */
static bool d3d_resize(int w, int h)
{
    if (!g_sc || !g_ctx11 || w <= 0 || h <= 0) return false;
    if (w == g_bw && h == g_bh) return true;

    g_ctx11->OMSetRenderTargets(0, NULL, NULL);
    if (g_rtv) { g_rtv->Release(); g_rtv = NULL; }
    HRESULT hr = g_sc->ResizeBuffers(2, (UINT)w, (UINT)h,
                                     DXGI_FORMAT_B8G8R8A8_UNORM, 0);
    if (FAILED(hr)) {
        ovlog("[dcm] ResizeBuffers 0x%08lX (%dx%d)", (unsigned long)hr, w, h);
        return false;
    }
    if (!d3d_rt()) return false;

    g_bw = w; g_bh = h;
    ovlog("[dcm] %dx%d hazir", w, h);
    return true;
}

/* ============================================================
   FAZ A: IMLECI + GIRDI (GetCursorPos delta)
   Yalnizca g_feed iken cagrilir. Menu acikken fiziksel fare
   serbesttir (OS imleci NULL ile gizli); menu imleci
   g_vcurPrev/g_vcur ile istemci alaninda izlenir.
   ============================================================ */
static void feed_input()
{
    if (!g_feed) return;               /* A: kapaliyken tek olay bile yok */
    ImGuiIO& io = ImGui::GetIO();
    const bool shmOn = (g_shm != NULL) && (g_shm->shim_ver != 0);

    if (g_open) {
        /* FAZ G: fiziksel imlec OYUNUN ISTEMCI ALANINDAN cikamaz.
           Kirpma dikdortgeni fit_layer() tarafindan her karede tazelenir. */
        if (g_clipValid) ClipCursor(&g_clip);
        else             ClipCursor(NULL);
        RECT rc;
        if (GetClientRect(g_ov, &rc)) {
            const float cw = (float)rc.right, ch = (float)rc.bottom;
            const float cx = cw * 0.5f, cy = ch * 0.5f;

            /* 1) fiziksel imlec konumu (istemci koordinati) */
            POINT p;
            if (!GetCursorPos(&p) || !ScreenToClient(g_ov, &p)) {
                p.x = (LONG)cx;
                p.y = (LONG)cy;
            }

            /* gorunurluk yeniden geldi: imleci fiziksele hizala (ziplama yok) */
            if (!g_vcurInit) {
                g_vcur = ImVec2(ImClamp((float)p.x, 0.f, cw),
                                ImClamp((float)p.y, 0.f, ch));
                g_vcurPrev = ImVec2((float)p.x, (float)p.y);
                g_vcurInit = true;
            }

            /* 2) delta = p - g_vcurPrev; >150 px = merkezleme sirisi -> 0 */
            float dx = (float)p.x - g_vcurPrev.x;
            float dy = (float)p.y - g_vcurPrev.y;
            if (dx < -150.f || dx > 150.f || dy < -150.f || dy > 150.f) {
                dx = 0.f;
                dy = 0.f;
            }
            g_vcur.x = ImClamp(g_vcur.x + dx, 0.f, cw);
            g_vcur.y = ImClamp(g_vcur.y + dy, 0.f, ch);
            g_vcurPrev   = ImVec2((float)p.x, (float)p.y);

            /* 3) kenar: 40 px icindeyse fiziksel imleci merkeze al
               (g_vcur ayni kalir; g_vcurPrev = merkez -> sonraki delta 0).
               HER KAREDE SetCursorPos YOK - yalnizca burada. */
            if (p.x < 40 || p.y < 40 ||
                p.x > (LONG)cw - 40 || p.y > (LONG)ch - 40) {
                POINT sc = { (LONG)cx, (LONG)cy };
                ClientToScreen(g_ov, &sc);
                ::SetCursorPos(sc.x, sc.y);
                g_vcurPrev = ImVec2(cx, cy);
            }

            io.AddMousePosEvent(g_vcur.x, g_vcur.y);

            /* kaynak artik GetCursorPos: biriken ham deltalari tuket */
            InterlockedExchange(&g_mdx, 0);
            InterlockedExchange(&g_mdy, 0);
            if (g_shm) {
                InterlockedExchange((volatile LONG*)&g_shm->dx, 0);
                InterlockedExchange((volatile LONG*)&g_shm->dy, 0);
            }

            /* kanit: imlec akisi + te tanit (5 sn'de bir) */
            {
                static ULONGLONG lastInp = 0;
                ULONGLONG n2 = GetTickCount64();
                if (n2 - lastInp >= 5000) {
                    lastInp = n2;
                    const LONG sx = InterlockedExchange(&g_mdxSum, 0);
                    const LONG sy = InterlockedExchange(&g_mdySum, 0);
                    const LONG fl = InterlockedExchange(&g_rawFlags, 0);
                    const LONG ab = InterlockedExchange(&g_rawAbs, 0);
                    CURSORINFO ci2 = { sizeof(ci2) };
                    int cshow = 0; long cpx = 0, cpy = 0; void* ch2 = NULL;
                    if (GetCursorInfo(&ci2)) {
                        cshow = (ci2.flags & CURSOR_SHOWING) ? 1 : 0;
                        cpx = ci2.ptScreenPos.x;
                        cpy = ci2.ptScreenPos.y;
                        ch2 = (void*)ci2.hCursor;
                    }
                    ovlog("[inp] menu acik vcur=%.0f,%.0f (merkez %.0f,%.0f) "
                          "kaynak=%s raw=%ld shim=%d dsum=%ld,%ld fl=0x%04X abs=%ld "
                          "cur=%d pt=%ld,%ld h=%p feed=%d vis=%d",
                          g_vcur.x, g_vcur.y, cx, cy,
                          shmOn ? "dinput-proxy" : "raw",
                          g_rawN, g_shm ? (int)g_shm->shim_seen : -1,
                          sx, sy, (unsigned)fl, ab,
                          cshow, cpx, cpy, ch2, g_feed ? 1 : 0,
                          g_vis ? 1 : 0);
                }
            }
        }
    } else {
        if (g_vcurInit) {                          /* madde 11 */
            g_vcurInit = false;
            g_vcur = ImVec2(0, 0);
            g_vcurPrev = ImVec2(0, 0);
        }
        InterlockedExchange(&g_mdx, 0);
        InterlockedExchange(&g_mdy, 0);
        /* FAZ 1 #2: menu KAPALIYKEN besleme YOK - AddMousePosEvent
           cagirilmaz, io.MousePos donuk kalir, imlec kalintisi olmaz. */
    }

    /* dugmeler (FAZ 1 #1): stub yayincisi varsa shm'deki ORIJINAL
       durum (bizi hook'lamiyor - farkli surec); stub yoksa GAKS. */
    {
        int bL, bR, bM;
        if (g_shm && g_shm->btn_ver) {
            bL = g_shm->btnL; bR = g_shm->btnR; bM = g_shm->btnM;
        } else {
            bL = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
            bR = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
            bM = (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
        }
        io.AddMouseButtonEvent(0, bL != 0);
        io.AddMouseButtonEvent(1, bR != 0);
        io.AddMouseButtonEvent(2, bM != 0);
    }

    /* tekerlek: proxy varsa oradan, yoksa raw input'tan */
    {
        LONG wh = 0;
        if (shmOn) wh = InterlockedExchange((volatile LONG*)&g_shm->wheel, 0);
        else       wh = InterlockedExchange(&g_wheel, 0);
        if (wh) io.AddMouseWheelEvent(0.0f, (float)wh / 120.0f);
    }

    /* FAZ A: katman acikken ImGui oku + OS imleci gizli (NULL) -> TEK imlec. */
    io.MouseDrawCursor = true;
    ::SetCursor(NULL);
}

/* gercek imlec tani: gorunurluk + konum + secili imlec (kanit) */
static void cur_diag(const char* tag)
{
    CURSORINFO ci = { sizeof(ci) };
    if (GetCursorInfo(&ci))
        ovlog("[cur] %s show=%d pt=%ld,%ld h=%p feed=%d llBtn=%ld rawBtn=%ld",
              tag, (ci.flags & CURSOR_SHOWING) ? 1 : 0,
              ci.ptScreenPos.x, ci.ptScreenPos.y, ci.hCursor,
              g_feed ? 1 : 0, g_llBtn, g_rawBtnEv);
    else
        ovlog("[cur] %s GetCursorInfo HATA %lu", tag, GetLastError());
}

/* raw input (RIDEV_INPUTSINK): oyun on planda olsa da fare deltalari
   overlay penceresine gelir. Menu imleci SADECE buradan beslenir;
   LL hook da OS imlecini dondurdugu icin iki imlec ayrisir. */
static void raw_mouse_init(HWND target)
{
    RAWINPUTDEVICE rid = {};
    rid.usUsagePage = 0x01;        /* generic desktop */
    rid.usUsage     = 0x02;        /* mouse */
    rid.dwFlags     = RIDEV_INPUTSINK;
    rid.hwndTarget  = target;
    if (!RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
        ovlog("[raw] RegisterRawInputDevices HATA %lu", GetLastError());
        return;
    }
    ovlog("[raw] fare raw input hazir (INPUTSINK %p)", target);
}

/* ============================================================
   GIRDI IZOLASYONU: oyuna enjekte edilen x86 dinput8 proxy'si ile
   ortak bellek. Proxy menude GetDeviceState'i sifirlar; gercek
   deltalar buradan gelir. Proxy yoksa raw input'a dusulur.
   ============================================================ */
static void shm_open()
{
    g_shmMap = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                  0, (DWORD)sizeof(ZinShm), ZIN_NAME);
    if (!g_shmMap) {
        ovlog("[shm] CreateFileMapping HATA %lu", GetLastError());
        return;
    }
    void* p = MapViewOfFile(g_shmMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ZinShm));
    if (!p) {
        ovlog("[shm] MapViewOfFile HATA %lu", GetLastError());
        return;
    }
    g_shm = (ZinShm*)p;
    if (g_shm->magic != ZIN_MAGIC || g_shm->ver != ZIN_VER) {
        memset(g_shm, 0, sizeof(ZinShm));
        g_shm->magic = ZIN_MAGIC;
        g_shm->ver   = ZIN_VER;
    }
    ovlog("[shm] hazir (ad=%ls boyut=%u) - proxy bekleniyor",
          ZIN_NAME, (unsigned)sizeof(ZinShm));
}

/* madde 10: tikla-gecir iki katmanli. WS_EX_TRANSPARENT menu
   acilis/kapanis TOGGLE'inda degistirilir (her karede degil -> mesaj
   seli yok); WM_NCHITTEST yedegi her durumda: kapali HTTRANSPARENT,
   acik HTCLIENT.
   NOACTIVATE bu fonksiyonda garanti edilir (tek seferlik,
   degismediyse yazilmaz). */
static void apply_clickthrough()
{
    LONG_PTR ex = GetWindowLongPtrW(g_ov, GWL_EXSTYLE);
    if ((ex & WS_EX_NOACTIVATE) == 0) {
        ex |= WS_EX_NOACTIVATE;
        SetWindowLongPtrW(g_ov, GWL_EXSTYLE, ex);
        ovlog("[ex] NOACTIVATE yeniden eklendi");
    }
}

/* ================= FAZ G/H: KATMAN = HEDEFIN ISTEMCI ALANI =================
   GetWindowRect KULLANILMAZ: pencereli modda istemci, pencere alanindan
   kucuktur; window rect kullanilsa kenarlar disari tasar. Her kare:
   GetClientRect(hedef) + ClientToScreen(hedef) -> {org, org+rc.right,
   org+rc.bottom}. Yalnizca degisince SetWindowPos(... SWP_SHOWWINDOW);
   hedef simge/gizli ise SW_HIDE, geri gelince yeniden konumla+gos ter. */
static void fit_layer(bool layerOn)
{
    static ULONGLONG lastLog = 0;

    /* Oyun gorunur oldugu surece katman ACIK kalir: ESP menude degil,
       oyun icinde cizilir. Yalniz hedef simge/gizli iken SW_HIDE. */
    const bool targetOk = g_ghwnd && IsWindow(g_ghwnd) &&
                          !IsIconic(g_ghwnd) && IsWindowVisible(g_ghwnd);
    if (!targetOk) {
        g_clipValid = false;
        LONG_PTR ex = GetWindowLongPtrW(g_ov, GWL_EXSTYLE);
        if (!(ex & WS_EX_TRANSPARENT))
            SetWindowLongPtrW(g_ov, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT);
        if (!g_geoHidden) {
            ShowWindow(g_ov, SW_HIDE);
            g_geoHidden = true;
            g_geoLastOk = false;
            ovlog("[g] hedef simge/gizli -> overlay SW_HIDE, clip birakildi");
        }
        return;
    }

    /* overlay'i oyun penceresine SAHIPLI yap: fullscreen gecislerinde
       z-order/mode degisimini yumusatir (reset korumasi) */
    {
        static bool s_owned = false;
        if (!s_owned) {
            s_owned = true;
            SetWindowLongPtrW(g_ov, GWLP_HWNDPARENT, (LONG_PTR)g_ghwnd);
            ovlog("[g] overlay oyuna sahiplendi");
        }
    }

    RECT rc;
    if (!GetClientRect(g_ghwnd, &rc)) return;
    if (rc.right <= 0 || rc.bottom <= 0) return;
    POINT org = { rc.left, rc.top };
    if (!ClientToScreen(g_ghwnd, &org)) return;
    const RECT want = { org.x, org.y,
                        org.x + rc.right, org.y + rc.bottom };

    if (g_geoHidden) {                    /* gizliden geri donus */
        ShowWindow(g_ov, SW_SHOWNA);
        g_geoHidden = false;
        g_geoLastOk = false;
    }

    if (!g_geoLastOk || want.left != g_geoLast.left ||
        want.top != g_geoLast.top || want.right != g_geoLast.right ||
        want.bottom != g_geoLast.bottom) {
        SetWindowPos(g_ov, HWND_TOPMOST, want.left, want.top,
                     want.right - want.left, want.bottom - want.top,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        g_geoLast = want;
        g_geoLastOk = true;
        ULONGLONG n = GetTickCount64();
        if (n - lastLog >= 1000) {
            lastLog = n;
            ovlog("[g] client fit x=%ld y=%ld w=%ld h=%ld",
                  want.left, want.top,
                  want.right - want.left, want.bottom - want.top);
        }
    }

    LONG_PTR ex = GetWindowLongPtrW(g_ov, GWL_EXSTYLE);
    if (layerOn) {
        g_clip = want;
        g_clipValid = true;
        /* FAZ H: menude TRANSPARENT kalkar, kirpma + OS imleci gizlenir */
        if (ex & WS_EX_TRANSPARENT)
            SetWindowLongPtrW(g_ov, GWL_EXSTYLE, ex & ~WS_EX_TRANSPARENT);
        ClipCursor(&g_clip);
        ::SetCursor(NULL);       /* her kare: oyun imleci her kare yeniliyor */
    } else {
        /* menu kapali: ESP cizilir ama tiklama oyuna gecer */
        g_clipValid = false;
        ClipCursor(NULL);
        if (!(ex & WS_EX_TRANSPARENT))
            SetWindowLongPtrW(g_ov, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT);
    }
}

/* tanisi: fg penceresinin pid'i + sinifi */
static void fg_info(char* buf, size_t n)
{
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    wchar_t cls[64] = L"?";
    if (fg) GetClassNameW(fg, cls, 63);
    char cs[64] = "?";
    WideCharToMultiByte(CP_UTF8, 0, cls, -1, cs, sizeof(cs), NULL, NULL);
    _snprintf_s(buf, n, _TRUNCATE, "fg=%p fgpid=%lu fgcls=%s ov=%p",
                fg, (unsigned long)pid, cs, g_ov);
}

/* ============================================================
   OZEL MENU IMLECI (13.12) - FAZ 1'DEN ITIBAREN PASIF
   FAZ 1: io.MouseDrawCursor=true ile ImGui'nin kendi ok'u cizilir;
   bu fonksiyon yedek olarak duruyor (cagrisi kaldirildi).
   ============================================================ */
static void draw_menu_cursor()
{
    if (!g_open) return;
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 p = io.MousePos;            /* = g_vcur */
    const float k = ui::px(1.1f);            /* ok olcek (1440p: ~1.1) */

    /* klasik 7 noktali ok; uc (0,0) = imlec konumu.
       Yildiz-sekilli (uc'dan gorunur) -> ucgen yelpazesiyla dolum
       tam ve kavisli bolge artefakti yok. */
    static const float A[7][2] = {
        { 0.f, 0.f }, { 0.f, 17.f }, { 4.1f, 13.4f }, { 6.9f, 20.1f },
        { 9.4f, 19.f }, { 6.6f, 12.4f }, { 11.6f, 12.4f },
    };
    auto P = [&](int i, float dx, float dy) {
        return ImVec2(p.x + A[i][0] * k + dx, p.y + A[i][1] * k + dy);
    };

    /* 1) golge: 1.6/2.2 px sag-asagi, siyah %45 */
    {
        const float sx = 1.6f * k, sy = 2.2f * k;
        for (int i = 1; i <= 5; i++)
            dl->AddTriangleFilled(P(i, sx, sy), P(i + 1, sx, sy),
                                  P(0, sx, sy), IM_COL32(0, 0, 0, 115));
    }
    /* 2) govde: beyaz (tema text) */
    {
        const ImU32 body = ui::u32(ui::col::text);
        for (int i = 1; i <= 5; i++)
            dl->AddTriangleFilled(P(i, 0, 0), P(i + 1, 0, 0), P(0, 0, 0),
                                  body);
    }
    /* 3) kenar: accent kapali polilin */
    {
        ImVec2 q[7];
        for (int i = 0; i < 7; i++) q[i] = P(i, 0, 0);
        dl->AddPolyline(q, 7, ui::u32(ui::col::accent), 1.3f * k,
                        ImDrawFlags_Closed);
    }
    /* 4) hover: tiklanabilir ogede uc etrafinda accent halka
          (widgets ImGui::SetMouseCursor(Hand) cagiriyor) */
    if (ImGui::GetMouseCursor() == ImGuiMouseCursor_Hand) {
        const float r = ui::px(9.f);
        dl->AddCircleFilled(p, r, ui::u32a(ui::col::accent, 0.18f), 24);
        dl->AddCircle(p, r, ui::u32a(ui::col::accent, 0.85f), 24,
                      ui::px(1.4f));
    }
    /* 5) tiklama dalgasi: 0.28 sn'de genisleyip solan accent halka */
    {
        static double tClk = -10.0;
        if (ImGui::IsMouseClicked(0)) tClk = ImGui::GetTime();
        const float t = (float)(ImGui::GetTime() - tClk);
        if (t >= 0.f && t < 0.28f) {
            const float u = t / 0.28f;
            const float r = ui::px(5.f) + ui::px(15.f) * u;
            dl->AddCircle(p, r, ui::u32a(ui::col::accent, 0.9f * (1.f - u)),
                          26, ui::px(1.6f));
        }
    }
}

/* ============================================================
   ANA KARE: hizalama + girdi + ImGui + DCOM sunumu
   ============================================================ */
/* perf biriktiricileri (frame asamalari -> [perf] satiri) */
static double g_pEsp = 0, g_pUi = 0, g_pGpu = 0;
static int    g_pN = 0;
static double now_ms(void)
{
    static LARGE_INTEGER f = { 0 };
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

static void frame()
{
    set_stage(ST_FRAME);
    RECT rc;
    if (!GetClientRect(g_ov, &rc)) return;
    const int cw = rc.right, ch = rc.bottom;
    if (cw <= 0 || ch <= 0) return;

    /* 5 + 1d: boyut degistiyse Reset */
    if (cw != g_bw || ch != g_bh) {
        if (!d3d_resize(cw, ch)) return;
    }

    apply_clickthrough();                /* madde 10: NOACTIVATE garanti (TRANSPARENT toggle acilis/kapanista) */

    /* FAZ A: feed yalniz katman acikken. Acilis/kapanis sirasi artik
       ana dongude (tek nokta) uygulaniyor; burada girdi beslemesi var. */
    if (g_feed) feed_input();

    /* --- ImGui NewFrame (manuel io: Win32 backend kullanilmiyor) --- */
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)cw, (float)ch);
    ULONGLONG t = GetTickCount64();
    io.DeltaTime = g_tickLast ? (float)(t - g_tickLast) / 1000.0f : (1.0f / 60.0f);
    g_tickLast = t;

    double t0 = now_ms();
    set_stage(ST_ESP);
    esp_frame();                         /* sozlesme: resolve + fps + log */
    double t1 = now_ms();

    /* FAZ A nobetci: NewFrame oncesi her karede kapaliyken cizim kapali. */
    if (!g_open) io.MouseDrawCursor = false;

    set_stage(ST_IMGUI);
    ImGui_ImplDX11_NewFrame();
    ImGui::NewFrame();
    esp_draw();                          /* FAZ 5: kutu/mesafe/snapline */
    ui::ui_show();                       /* FAZ 7: gercek ZULA UI v1 (kapaliyken erken cikar) */
    // draw_menu_cursor();               /* FAZ 1: ImGui ok'u (MouseDrawCursor=true) kullanilir */
    ImGui::EndFrame();
    ImGui::Render();
    double t2 = now_ms();

    /* --- DCOM: premultiplied saydam zemin + ciz + sun (readback YOK) --- */
    const float clr[4] = { 0.f, 0.f, 0.f, 0.f };
    g_ctx11->OMSetRenderTargets(1, &g_rtv, NULL);
    g_ctx11->ClearRenderTargetView(g_rtv, clr);   /* madde 6: (0,0,0,0) */
    set_stage(ST_RENDER);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    set_stage(ST_PRESENT);
    {
        const HRESULT hr = g_sc->Present(1, 0);   /* flip sequential + vsync */
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
            /* cihaz kaybi (TDR/surucu): GPU kaynagini tam yeniden kur.
               ImGui baglami backend shutdown+init ile ayakta kalir. */
            ovlog("[dev] Present 0x%08lX - cihaz kayboldu, yeniden kurulum",
                  (unsigned long)hr);
            Note("Grafik cihazi kayboldu (0x%08lX) - overlay yeniden kuruluyor",
                 (unsigned long)hr);
            ImGui_ImplDX11_Shutdown();
            dcomp_shutdown();               /* rtv + sc + DComp birak */
            if (g_ctx11) { g_ctx11->Release(); g_ctx11 = NULL; }
            if (g_dev11) { g_dev11->Release(); g_dev11 = NULL; }
            if (d3d_init(cw, ch) && ImGui_ImplDX11_Init(g_dev11, g_ctx11)) {
                g_tickLast = 0;
                ovlog("[dev] cihaz yeniden kuruldu (%dx%d)", cw, ch);
            } else {
                ovlog("[dev] cihaz yeniden kurulum BASARISIZ");
            }
        }
    }
    set_stage(ST_PERF);
    double t3 = now_ms();

    g_pEsp += t1 - t0;
    g_pUi  += t2 - t1;
    g_pGpu += t3 - t2;
    g_pN++;
}

static LRESULT __stdcall wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;     /* tikla -> odak/foreground DEGISMEZ */
    case WM_SETCURSOR:
        /* FAZ H: menu acikken VARSAYILAN ISLEME ENGEL - hit-test
           kisiti YOK (HTCLIENT/HTCAPTION fark etmez). OS imleci NULL. */
        if (g_open) {
            ::SetCursor(NULL);
            return TRUE;
        }
        break;
    case WM_ACTIVATE:
        /* FAZ B: aktivasyon sonrasi z-order tek sefer daha tazelenir. */
        if (g_open) {
            SetWindowPos(g_ov, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            ovlog("[z] WM_ACTIVATE topmost tekrar prev=%p",
                  GetWindow(g_ov, GW_HWNDPREV));
        }
        break;                       /* DefWindowProc aktivasyonu isler */
    case WM_NCHITTEST:
        /* KAPALI: HTTRANSPARENT -> tiklama hedefe gecer.
           ACIK: HTCLIENT -> overlay alir. Foreground KARARDA YOK. */
        if (!g_open) return HTTRANSPARENT;
        return HTCLIENT;
    case WM_INPUT:
        /* menu acikken sanal imlecin TEK kaynagi: raw fare deltalari */
        if (g_open) {
            RAWINPUT ri;
            UINT sz = sizeof(ri);
            const UINT got = GetRawInputData((HRAWINPUT)l, RID_INPUT, &ri, &sz,
                                             sizeof(RAWINPUTHEADER));
            if (got != (UINT)-1 && got && ri.header.dwType == RIM_TYPEMOUSE) {
                const RAWMOUSE& rm = ri.data.mouse;
                InterlockedIncrement(&g_rawN);
                InterlockedOr(&g_rawFlags, (LONG)rm.usFlags);
                if (!(rm.usFlags & MOUSE_MOVE_ABSOLUTE)) {
                    if (rm.lLastX) {
                        InterlockedExchangeAdd(&g_mdx, rm.lLastX);
                        InterlockedExchangeAdd(&g_mdxSum, rm.lLastX);
                    }
                    if (rm.lLastY) {
                        InterlockedExchangeAdd(&g_mdy, rm.lLastY);
                        InterlockedExchangeAdd(&g_mdySum, rm.lLastY);
                    }
                    /* ilk 16 ham ornek: sag harekette dx>0 gelmiyor mu?
                       dev=0 ise giris ENJEKTE ediliyor demektir */
                    const LONG mv = InterlockedIncrement(&g_rawMv);
                    if (mv <= 16)
                        ovlog("[raw] mv dx=%ld dy=%ld fl=0x%04X dev=%p",
                              (long)rm.lLastX, (long)rm.lLastY,
                              (unsigned)rm.usFlags, ri.header.hDevice);
                } else {
                    /* MUTLAK hareket: ham kaynak yolu bunlari ATLIYOR.
                       Bir sanal fare MUTLAK gonderiyorsa imlec kaymasinin
                       gorunmeyen sebebi budur - degerleri logla. */
                    const LONG ab = InterlockedIncrement(&g_rawAbs);
                    if (ab <= 8)
                        ovlog("[raw] ABS atlanan dx=%ld dy=%ld fl=0x%04X dev=%p",
                              (long)rm.lLastX, (long)rm.lLastY,
                              (unsigned)rm.usFlags, ri.header.hDevice);
                }
                if (rm.usButtonFlags) {
                    LONG n = InterlockedIncrement(&g_rawBtnEv);
                    if (n <= 20)
                        ovlog("[raw] btn fl=0x%04X data=%d (toplam %ld)",
                              (unsigned)rm.usButtonFlags, (int)rm.usButtonData, n);
                }
                if (rm.usButtonFlags & RI_MOUSE_WHEEL)
                    InterlockedExchangeAdd(&g_wheel, (LONG)(SHORT)rm.usButtonData);
            }
        }
        break;                       /* DefWindowProc: sistem temizligi */
    }
    return DefWindowProcW(h, m, w, l);
}

int APIENTRY wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR cmd, int)
{
    /* PER_MONITOR_AWARE_V2 (4) - pencere olcumunden ONCE */
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    /* --- FAZ 7: UI config + offset tablosu (C:\zula\cheat.ini / offsets.ini) --- */
    cfg_load();

    /* --- pid (6) --- */
    for (wchar_t* p = cmd; p && *p; ) {
        if (wcsncmp(p, L"--pid", 5) == 0) {
            wchar_t* q = p + 5;
            while (*q == L' ' || *q == L'=') q++;
            g_pid = (DWORD)_wtoi(q);
            break;
        }
        while (*p && *p != L' ') p++;
        while (*p == L' ') p++;
    }
    if (!g_pid) g_pid = pid_auto();
    if (!g_pid) { ovlog("[hata] oyun pid bulunamadi (kod=2)"); return 2; }

    /* --- surucu (6, 3c) --- */
    g_drv = drv_open();
    if (g_drv == INVALID_HANDLE_VALUE) {
        /* salt UI modu: menu yine acilir; bellek ozellikleri kapali.
           (surucu yoksa resolve/ESP zaten atlanir) */
        ovlog("[uyari] surucu yok - salt UI modu");
    }

    /* --- oyun process handle (3d) --- */
    g_game = OpenProcess(SYNCHRONIZE, FALSE, g_pid);
    if (!g_game) { ovlog("[hata] oyun handle alinamadi (kod=1)"); return 1; }

    /* FAZ A: OS imleci kapaliyken sisteminki, acikken NULL+ImGui oku. */

    /* --- sinif kaydi (1f) --- */
    WNDCLASSEXW wc = { sizeof(wc) };
    wc.style         = 0;                  /* CS_DROPSHADOW YOK (1d) */
    wc.lpfnWndProc   = wnd_proc;
    wc.hInstance     = hInst;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = OVN;
    if (!RegisterClassExW(&wc)) { ovlog("[hata] sinif kaydi (kod=1)"); return 1; }

    /* --- 1b: gizli sahip penceresi --- */
    g_owner = CreateWindowExW(0, OVN, L"", WS_POPUP,
                              0, 0, 0, 0, NULL, NULL, hInst, NULL);
    if (!g_owner) { ovlog("[hata] sahip pencere (kod=1)"); return 1; }
    ShowWindow(g_owner, SW_HIDE);

    /* --- 4/1c: overlay penceresi (DCOM: WS_EX_LAYERED YOK,
       WS_EX_NOREDIRECTIONBITMAP -> DWM bu pencereyi yeniden
       yonlendirmez, icerik composition visual'dan gelir) --- */
    g_ov = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW |
                           WS_EX_NOACTIVATE | WS_EX_TRANSPARENT |
                           WS_EX_NOREDIRECTIONBITMAP,
                           OVN, L"", WS_POPUP,
                           0, 0, 0, 0, g_owner, NULL, hInst, NULL);
    if (!g_ov) { ovlog("[hata] overlay pencere (kod=1)"); return 1; }
    /* FAZ G: kenarlik YOK - caption/thickframe soke, class style zaten 0
       (CS_DROPSHADOW yok). Boylece window rect = client rect. */
    {
        LONG_PTR st = GetWindowLongPtrW(g_ov, GWL_STYLE);
        st &= ~(WS_CAPTION | WS_THICKFRAME);
        SetWindowLongPtrW(g_ov, GWL_STYLE, st);
        LONG_PTR cs = GetClassLongPtrW(g_ov, GCL_STYLE);
        ovlog("[g] stil caption=%d thickframe=%d dropshadow=%d",
              (int)((st & WS_CAPTION) != 0),
              (int)((st & WS_THICKFRAME) != 0),
              (int)((cs & CS_DROPSHADOW) != 0));
    }
    ovlog("[dcm] NOREDIRECTIONBITMAP + baslangic TRANSPARENT (menu kapali -> tiklama oyuna)");

    /* --- DCOM: D3D11 + composition swapchain + ImGui (FAZ 2) --- */
    {
        RECT rc0 = { 0, 0, 0, 0 };
        GetClientRect(g_ov, &rc0);
        if (!d3d_init(rc0.right - rc0.left, rc0.bottom - rc0.top)) {
            ovlog("[hata] dcomp/imgui init (kod=1)");
            return 1;
        }
    }

    /* --- FAZ 4: IOCTL katmani + resolve (17/18) --- */
    if (!mem_open()) {
        ovlog("[uyari] surucu yok - resolve atlandi (scan=2)");
    } else {
        bool r = off_resolve(g_pid);
        ovlog("[resolve] sonuc=%d alan=%d verOk=%d",
              r ? 1 : 0, g_off.fields, g_off.verOk ? 1 : 0);
    }

    g_ghwnd = find_game_wnd(g_pid);
    {
        RECT rOv = { 0, 0, 0, 0 }, rGm = { 0, 0, 0, 0 };
        GetWindowRect(g_ov, &rOv);
        if (g_ghwnd) GetClientRect(g_ghwnd, &rGm);
        HWND fg = GetForegroundWindow();
        ovlog("[basladi] pid=%lu hwnd=%p visible=%d ovRect=%ld,%ld-%ld,%ld "
              "oyunClient=%ldx%ld oyunPencere=%p fg=%p surucu=%p",
              g_pid, g_ov, IsWindowVisible(g_ov) ? 1 : 0,
              rOv.left, rOv.top, rOv.right, rOv.bottom,
              rGm.right - rGm.left, rGm.bottom - rGm.top,
              g_ghwnd, fg, g_drv);
    }

    /* --- GOREV 1: global hotkey thread (tek INSERT kaynagi) --- */
    {
        HANDLE hth = CreateThread(NULL, 0, hotkey_thread, NULL, 0, NULL);
        if (hth) { CloseHandle(hth); ovlog("[hk] thread baslatildi"); }
        else     { ovlog("[hk] thread OLUSTURULAMADI err=%lu", GetLastError()); }
    }

    /* --- HANG TANI: asama izleyici thread --- */
    {
        HANDLE hw = CreateThread(NULL, 0, stage_watch, NULL, 0, NULL);
        if (hw) { CloseHandle(hw); ovlog("[wd] thread baslatildi"); }
        else     { ovlog("[wd] thread OLUSTURULAMADI err=%lu", GetLastError()); }
    }

    /* --- imlec ayrimi: raw fare girdisi (menu sanal imleci) --- */
    raw_mouse_init(g_owner);

    /* --- girdi izolasyonu: proxy ile ortak bellek --- */
    shm_open();

    /* ================= ANA DONGU (5, 1d, 1e, 3d) ================= */
    for (;;) {
        ULONGLONG tIter = GetTickCount64();      /* perf: dongu basi */
        set_stage(ST_LOOP);

        /* girdi izolasyonu: proxy'ye menu durumu + heartbeat (her kare) */
        if (g_shm) {
            g_shm->menu_open = g_open ? 1 : 0;
            g_shm->hb = (unsigned int)GetTickCount();
            if (!g_shmLog && g_shm->shim_ver) {
                g_shmLog = true;
                ovlog("[shm] dinput8 proxy baglandi - menu girdi izolasyonu AKTIF");
            }
        }

        /* ===== KRITIK: main thread PENCERE MESAJLARINI pompalamali =====
           Bu thread g_ov/g_owner pencerelerinin sahibi. PeekMessage/
           DispatchMessage olmadan WM_NCHITTEST, WM_ACTIVATE,
           WM_DISPLAYCHANGE gibi SENKRON mesajlar yanitsiz kalir;
           Windows 5 sn sonra "yanit vermiyor" (AppHangB1) der,
           menu/overlay kapanir. (Eski hata: pompa yoktu.) */
        {
            bool quit = false;
            MSG msg;
            while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) { quit = true; break; }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (quit) break;
        }
        if (WaitForSingleObject(g_game, 0) != WAIT_TIMEOUT) {   /* 3d */
            ovlog("[cikis] oyun kapandi - handle birakildi");
            break;
        }

        if (!g_ghwnd || !IsWindow(g_ghwnd)) {
            g_ghwnd = find_game_wnd(g_pid);
            if (!g_ghwnd) { Sleep(200); continue; }
            ovlog("[wnd] oyun penceresi bulundu %p", g_ghwnd);
        }

        /* FAZ G: eski MoveWindow yolu KALDIRILDI. Katman dikdortgeni
           artik fit_layer() icinde GetClientRect+ClientToScreen ile
           hesaplanir; GetWindowRect KULLANILMAZ. */

        /* ===== FAZ A/B/G: gorunurluk + katman gecisi (TEK NOKTA) =====
           Karar YALNIZ: g_open && hedef_hwnd gecerli && !IsIconic.
           GetForegroundWindow KARARA KATILMAZ (yalnizca log kaniti). */
        {
            static bool wasOn = false;
            static ULONGLONG lastZ = 0;
            const ULONGLONG nw = GetTickCount64();
            const bool valid = (g_ghwnd != NULL) && IsWindow(g_ghwnd);
            const bool iconic = valid && IsIconic(g_ghwnd);
            const bool visible = valid && IsWindowVisible(g_ghwnd);
            /* FAZ G: !IsWindowVisible de gizleme sebebidir; boylece
               imlec/kirpma/stub blok da kapanis yolundan gezer. */
            const bool layerOn = (g_open != false) && valid && !iconic && visible;

            if (layerOn && !wasOn) {
                /* --- ACILIS: siralar tam (FAZ A + FAZ B) --- */
                if (!g_dcp) {
                    RECT rc0 = { 0, 0, 0, 0 };
                    GetClientRect(g_ov, &rc0);
                    dcomp_init(rc0.right - rc0.left, rc0.bottom - rc0.top);
                }
                /* 1) TRANSPARENT kaldir */
                {
                    LONG_PTR ex = GetWindowLongPtrW(g_ov, GWL_EXSTYLE);
                    SetWindowLongPtrW(g_ov, GWL_EXSTYLE, ex & ~WS_EX_TRANSPARENT);
                }
                /* 2) TOPMOST (NOACTIVATE) */
                SetWindowPos(g_ov, HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                /* 3) SHOWNA */
                ShowWindow(g_ov, SW_SHOWNA);
                /* 4) clip birak */
                ClipCursor(NULL);
                /* 5) merkeze SetCursorPos (tek sefer) */
                {
                    RECT rc = { 0, 0, 0, 0 };
                    GetClientRect(g_ov, &rc);
                    const long cx = (rc.left + rc.right) / 2;
                    const long cy = (rc.top + rc.bottom) / 2;
                    POINT sc = { cx, cy };
                    ClientToScreen(g_ov, &sc);
                    ::SetCursorPos(sc.x, sc.y);
                    g_vcur = g_vcurPrev = ImVec2((float)cx, (float)cy);
                    g_vcurInit = true;
                }
                /* 6) ImGui oku + OS imleci gizle */
                ImGui::GetIO().MouseDrawCursor = true;
                ::SetCursor(NULL);
                /* 7) girdi beslemesini AC */
                g_feed = true;
                g_vis = true;
                g_tickLast = 0;
                lastZ = nw;

                InterlockedExchange(&g_mdx, 0);      InterlockedExchange(&g_mdy, 0);
                InterlockedExchange(&g_wheel, 0);    InterlockedExchange(&g_llBtn, 0);
                InterlockedExchange(&g_rawBtnEv, 0); InterlockedExchange(&g_mdxSum, 0);
                InterlockedExchange(&g_mdySum, 0);   InterlockedExchange(&g_rawAbs, 0);
                InterlockedExchange(&g_rawMv, 0);    InterlockedExchange(&g_rawFlags, 0);
                if (g_shm) {
                    InterlockedExchange((volatile LONG*)&g_shm->dx, 0);
                    InterlockedExchange((volatile LONG*)&g_shm->dy, 0);
                    InterlockedExchange((volatile LONG*)&g_shm->wheel, 0);
                    g_shm->menu_open = 1;
                    g_shm->hb = (unsigned int)GetTickCount();
                }

                /* B: hedef topmost kaniti + exclusive fullscreen zorlama */
                if (valid) {
                    LONG_PTR tex = GetWindowLongPtrW(g_ghwnd, GWL_EXSTYLE);
                    ovlog("[z] acilis hedef=%p topmost=%d",
                          g_ghwnd, (int)((tex & WS_EX_TOPMOST) != 0));
                    LONG_PTR st = GetWindowLongPtrW(g_ghwnd, GWL_STYLE);
                    if (st & (WS_CAPTION | WS_THICKFRAME)) {
                        HMONITOR hm = MonitorFromWindow(g_ghwnd,
                                                       MONITOR_DEFAULTTONEAREST);
                        MONITORINFO mi = { sizeof(mi) };
                        RECT gr = { 0, 0, 0, 0 };
                        GetWindowRect(g_ghwnd, &gr);
                        if (GetMonitorInfoW(hm, &mi)) {
                            const RECT& m = mi.rcMonitor;
                            if (gr.left >= m.left - 8 && gr.left <= m.left + 8 &&
                                gr.top >= m.top - 8 && gr.top <= m.top + 8 &&
                                gr.right >= m.right - 8 && gr.right <= m.right + 8 &&
                                gr.bottom >= m.bottom - 8 && gr.bottom <= m.bottom + 8) {
                                SetWindowLongPtrW(g_ghwnd, GWL_STYLE,
                                                  st & ~(WS_CAPTION | WS_THICKFRAME));
                                SetWindowPos(g_ghwnd, HWND_TOP, m.left, m.top,
                                             m.right - m.left, m.bottom - m.top,
                                             SWP_FRAMECHANGED | SWP_NOACTIVATE |
                                             SWP_NOZORDER);
                                ovlog("[z] hedef borderless fullscreen yapildi");
                            }
                        }
                    }
                }
                cur_diag("acilis");
                {
                    char fi[160]; fg_info(fi, sizeof(fi));
                    ovlog("[menu] ACILIS ex&~TRANSPARENT -> TOPMOST -> SHOWNA -> "
                          "clip -> merkez -> MouseDrawCursor -> feed | %s", fi);
                }
            } else if (!layerOn && wasOn) {
                /* --- KAPANIS: FAZ A sirasi --- */
                ImGui::GetIO().MouseDrawCursor = false;
                ::SetCursor(::LoadCursorW(NULL, (LPCWSTR)IDC_ARROW));
                g_feed = false;
                g_vcur = g_vcurPrev = ImVec2(0, 0);
                g_vcurInit = false;
                ClipCursor(NULL);
                {
                    LONG_PTR ex = GetWindowLongPtrW(g_ov, GWL_EXSTYLE);
                    if (!(ex & WS_EX_TRANSPARENT))
                        SetWindowLongPtrW(g_ov, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT);
                }
                ShowWindow(g_ov, SW_SHOWNA);   /* ESP icin ACIK kalir */
                if (g_shm) {
                    g_shm->menu_open = 0;
                    g_shm->hb = (unsigned int)GetTickCount();
                    InterlockedExchange((volatile LONG*)&g_shm->dx, 0);
                    InterlockedExchange((volatile LONG*)&g_shm->dy, 0);
                    InterlockedExchange((volatile LONG*)&g_shm->wheel, 0);
                }
                cur_diag("kapanis");
                ovlog("[menu] KAPANIS MouseDrawCursor=0 -> IDC_ARROW -> feed=0 "
                      "-> vcur=0 -> clip -> TRANSPARENT -> hide");
            }
            wasOn = layerOn;
            /* g_vis = OYUN ON PLANDA: menu kapaliyken de ESP render edilir */
            g_vis = valid && !iconic && visible &&
                    (layerOn || GetForegroundWindow() == g_ghwnd);

            /* FAZ B: katman acikken 300 ms'de bir ayni SetWindowPos */
            if (layerOn && (nw - lastZ) >= 300) {
                lastZ = nw;
                SetWindowPos(g_ov, HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                ovlog("[z] 300ms topmost tekrar prev=%p",
                      GetWindow(g_ov, GW_HWNDPREV));
            }

            /* FAZ G/H: her karede tam istemci alanina oturt + kirp + imlec */
            fit_layer(layerOn);
        }

        /* resolve tazeleme: me/player/anchor sonradan dolar (5 sn) */
        {
            static ULONGLONG lastRef = 0;
            ULONGLONG nw = GetTickCount64();
            if (nw - lastRef >= 5000) {
                lastRef = nw;
                off_refresh(g_pid);
            }
        }

        /* FAZ 7: Sistem sayfasi butonlari (Yeniden coz / Cikar) */
        {
            uint32_t rq = ctl_take_req(ZF_REQ_RESCAN | ZF_REQ_EJECT);
            if (rq & ZF_REQ_RESCAN) {
                bool r = off_resolve(g_pid);
                ovlog("[ctl] rescan istegi -> %d", r ? 1 : 0);
            }
            if (rq & ZF_REQ_EJECT) {
                mem_close();
                ovlog("[ctl] eject istegi -> surucu handle birakildi");
            }
        }

        ULONGLONG tFrame0 = GetTickCount64();
        /* ESP oyun icinde: menu kapaliyken 5 fps sun (D3D cihaz yuku) */
        static ULONGLONG tEsp = 0;
        const ULONGLONG nEsp = GetTickCount64();
        bool doFrame = g_open || (nEsp - tEsp >= 200);
        if (doFrame) tEsp = nEsp;
        /* DComp'i ilk gorunur karede kur (menu acilmasini BEKLEME) */
        if (g_vis && !g_dcp) {
            RECT r0 = { 0, 0, 0, 0 };
            GetClientRect(g_ov, &r0);
            dcomp_init(r0.right - r0.left, r0.bottom - r0.top);
        }
        if (g_vis && g_dcp && doFrame) frame();
        ULONGLONG tFrame1 = GetTickCount64();

        ULONGLONG tFlush0 = GetTickCount64();
        set_stage(ST_FLUSH);
        /* FAZ E: SOZLESME = pan/tilt yazimi DwmFlush() DONUSUNDEN HEMEN SONRA.
           Eski kodda cagri g_vis'e bagliydi; g_vis == g_open oldugu icin
           aim_frame() icindeki `if (g_open) return` ile carpisip HIC
           tetiklenmiyordu. Artik menu KAPALIYKEN de (cfg.aim aciksa)
           DwmFlush -> aim_frame() calisir; menu acikken aim_frame()
           kendi guard'i ile dondugu icin kamera oynamaz. */
        /* DwmFlush her dongude degil, yalniz sunulan karede */
        if (doFrame && (cfg.aim || g_vis)) DwmFlush();
        aim_frame();
        set_stage(ST_PERF);
        ULONGLONG tFlush1 = GetTickCount64();

        /* --- perf olcumu (10 sn penceresi, yalnizca gorunurken) --- */
        {
            static ULONGLONG pT0 = 0;
            static double pLoop = 0, pFrame = 0, pFlush = 0;
            static int pN = 0;
            if (g_vis) {
                if (!pT0) pT0 = tIter;
                pLoop  += (double)(tFlush1 - tIter);
                pFrame += (double)(tFrame1 - tFrame0);
                pFlush += (double)(tFlush1 - tFlush0);
                pN++;
                if (tFlush1 - pT0 >= 10000 && pN > 0) {
                    double n = g_pN > 0 ? (double)g_pN : 1.0;
                    ovlog("[perf] 10sn: dongu=%.1fms kare=%.1fms flush=%.1fms kareSay=%d "
                          "esp=%.1f ui=%.1f gpu=%.1f",
                          pLoop / pN, pFrame / pN, pFlush / pN, pN,
                          g_pEsp / n, g_pUi / n, g_pGpu / n);
                    pT0 = 0; pLoop = pFrame = pFlush = 0; pN = 0;
                    g_pEsp = g_pUi = g_pGpu = 0; g_pN = 0;
                }
            } else {
                pT0 = 0; pLoop = pFrame = pFlush = 0; pN = 0;
            }
        }

        /* odak yokken bos donus yok: CPU'yu birak (Alt+Tab'da sistem
           kilitlenmesi hissini onler). Hotkey thread'i etkilenmez. */
        if (!g_vis) Sleep(8); else if (!g_open) Sleep(10);
    }

    /* --- temizlik (3c: handle birak) --- */
    if (g_dev11) ImGui_ImplDX11_Shutdown();
    ImGui::DestroyContext();
    if (g_rtv)  g_rtv->Release();
    if (g_dcv)  g_dcv->Release();
    if (g_tgt)  g_tgt->Release();
    if (g_dcp)  g_dcp->Release();
    if (g_sc)   g_sc->Release();
    if (g_ctx11) g_ctx11->Release();
    if (g_dev11) g_dev11->Release();
    if (g_ov)     DestroyWindow(g_ov);
    if (g_owner)  DestroyWindow(g_owner);
    ::SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_ARROW));
    if (g_game)   CloseHandle(g_game);
    if (g_drv != INVALID_HANDLE_VALUE) CloseHandle(g_drv);
    ovlog("[cikis] overlay kapandi (kod=0)");
    return 0;
}
