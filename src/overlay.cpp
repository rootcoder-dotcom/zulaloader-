/* ============================================================
   overlay.exe - DIS MIMARI (FAZ 1 + FAZ 2)
   Oyuna DLL GIRMEZ. Ayr surec: surucu IOCTL handle'i + kendi
   seffaf penceresi.

   FAZ 1 (gorunmezlik):
   1a WinMain + SUBSYSTEM:WINDOWS (konsol YOK)
   1b gizli sahip penceresi: 0x0, WS_POPUP, SW_HIDE, hwndParent
   1c WS_EX_TOOLWINDOW|NOACTIVATE|LAYERED|TOPMOST (+TRANSPARENT).
      WS_EX_APPWINDOW ASLA. Tepsi ikonu YOK.
   1d tam istemci alani: GetClientRect+ClientToScreen+MoveWindow,
      kenarlik 0, CS_DROPSHADOW kapali. LWA_COLORKEY = saf siyah.
   1e IsIconic veya foreground != oyun -> SW_HIDE / SW_SHOWNOACTIVATE
   1f sinif "ZulaHelper"; surec adi ZulaHelper.exe (build kopyalar)
   6  --pid N; surucu \\.\zuladrv2 -> GLOBALROOT fallback
   3d oyun kapaninca overlay kendini kapatir.

   FAZ 2 (sanal imlec + girdi):
   8  io.MouseDrawCursor = true, ::SetCursor(NULL)
   9  her karede ClipCursor(NULL); menu ACIKKEN: GetCursorPos ->
      ScreenToClient -> merkezden sapma -> g_vcur'ye ekle -> ImClamp
      -> SetCursorPos(merkez) -> AddMousePosEvent(g_vcur).
      AddMouseButtonEvent L/R = GetAsyncKeyState.
  10  menu acikken WS_EX_TRANSPARENT kaldirilir, kapaliyken eklenir.
  11  g_vcur menü kapaninca sifirlanir.
  RENDER: ImGui (DX9 offscreen) -> GetRenderTargetData -> DIB ->
      WM_PAINT BitBlt. Present YOK (layered pencereye DWM dokunmaz).
   ============================================================ */
#include <Windows.h>
#include <d3d9.h>
#include <dwmapi.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cstdarg>

#include "imgui.h"
#include "imgui_internal.h"   /* ImClamp */
#include "imgui_impl_dx9.h"
#include "mem.h"              /* FAZ 4: IOCTL + resolve */
#include "esp.h"              /* FAZ 5: entity tarama + cizim */

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "d3d9.lib")

#define OVN L"ZulaHelper"        /* 1f: sinif + pencere adi */

static HWND      g_owner = NULL;
static HWND      g_ov    = NULL;
static DWORD     g_pid   = 0;
static HANDLE    g_game  = NULL;    /* SYNCHRONIZE - kapanis izleme (3d) */
static HANDLE    g_drv   = INVALID_HANDLE_VALUE;  /* 3c: overlay acar */
static bool      g_vis   = false;
static HWND      g_ghwnd = NULL;

/* --- FAZ 2: sanal imlec + menu durumu --- */
static bool   g_open      = false;  /* menu - FAZ 7'de acilir; simdi hep kapali */
static ImVec2 g_vcur      = ImVec2(0, 0);
static bool   g_vcurInit  = false;

/* --- FAZ 2: DX9 offscreen + DIB cizim hatti --- */
static IDirect3D9*        g_d3d = NULL;
static IDirect3DDevice9*  g_dev = NULL;
static D3DPRESENT_PARAMETERS g_pp = {};
static LPDIRECT3DSURFACE9 g_sysSurf = NULL;   /* GetRenderTargetData hedefi */
static HDC    g_memDC = NULL;
static HBITMAP g_dib = NULL;
static HBITMAP g_oldBmp = NULL;   /* DC'ye eski bitmap (temizlik) */
static void*  g_dibBits = NULL;
static int    g_bw = 0, g_bh = 0;             /* backbuffer boyutu */
static ULONGLONG g_tickLast = 0;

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
   DX9 OFFSCREEN PIPELINE
   Pencereye DWM sunumu YAPILMAZ: backbuffer -> sistem surface
   -> DIB -> WM_PAINT BitBlt. Present cagrilmaz.
   ============================================================ */
static bool d3d_init()
{
    g_d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (!g_d3d) { ovlog("[d3d] Direct3DCreate9 BAŞARISIZ"); return false; }

    ZeroMemory(&g_pp, sizeof(g_pp));
    g_pp.Windowed               = TRUE;
    g_pp.SwapEffect             = D3DSWAPEFFECT_DISCARD;
    g_pp.hDeviceWindow          = g_ov;
    g_pp.BackBufferFormat       = D3DFMT_UNKNOWN;
    g_pp.BackBufferWidth        = 1;      /* ilk 1x1, ilk karede Reset */
    g_pp.BackBufferHeight       = 1;
    g_pp.PresentationInterval   = D3DPRESENT_INTERVAL_IMMEDIATE;
    g_pp.Flags                  = 0;

    HRESULT hr = g_d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, g_ov,
                                     D3DCREATE_HARDWARE_VERTEXPROCESSING,
                                     &g_pp, &g_dev);
    if (FAILED(hr)) {
        ovlog("[d3d] CreateDevice hatasi=0x%08lX", (unsigned long)hr);
        return false;
    }

    ImGui::CreateContext();
    if (!ImGui_ImplDX9_Init(g_dev)) { ovlog("[imgui] DX9 init BAŞARISIZ"); return false; }
    ImGui::GetIO().MouseDrawCursor = false;   /* madde 8: g_open ile yonetilir */
    ovlog("[d3d] offscreen device + ImGui hazir");
    return true;
}

/* boyut degistimi -> Reset + DIB + sistem surface yenile */
static bool d3d_resize(int w, int h)
{
    if (!g_dev || w <= 0 || h <= 0) return false;
    if (w == g_bw && h == g_bh) return true;

    /* modern ImGui'de OnLostDevice/OnResetDevice YOK: device Reset
       D3DPOOL_DEFAULT font texture'larini dusurur -> backend'i
       birak + yeniden kur (ImGui context ayakta kalir). */
    ImGui_ImplDX9_Shutdown();
    if (g_sysSurf) { g_sysSurf->Release(); g_sysSurf = NULL; }
    if (g_dib) {
        if (g_memDC) SelectObject(g_memDC, g_oldBmp);
        DeleteObject(g_dib);
        g_dib = NULL;
    }
    if (g_memDC) { DeleteDC(g_memDC); g_memDC = NULL; }
    g_dibBits = NULL;

    g_pp.BackBufferWidth  = (UINT)w;
    g_pp.BackBufferHeight = (UINT)h;
    HRESULT hr = g_dev->Reset(&g_pp);
    if (FAILED(hr)) {
        ovlog("[d3d] Reset hatasi=0x%08lX (%dx%d)", (unsigned long)hr, w, h);
        return false;
    }
    ImGui_ImplDX9_Init(g_dev);

    /* backbuffer formati ile AYNI formatta sistem surface */
    IDirect3DSurface9* bb = NULL;
    D3DSURFACE_DESC bd = {};
    if (SUCCEEDED(g_dev->GetRenderTarget(0, &bb)) && bb) {
        bb->GetDesc(&bd);
        bb->Release();
    }
    D3DFORMAT fmt = (bd.Format != D3DFMT_UNKNOWN) ? bd.Format : D3DFMT_X8R8G8B8;
    if (FAILED(g_dev->CreateOffscreenPlainSurface(w, h, fmt,
                D3DPOOL_SYSTEMMEM, &g_sysSurf, NULL))) {
        ovlog("[d3d] sistem surface olusturulamadi");
        return false;
    }

    /* top-down 32bpp DIB (WM_PAINT BitBlt kaynagi) */
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = w;
    bi.bmiHeader.biHeight      = -h;      /* top-down */
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    g_memDC = CreateCompatibleDC(NULL);
    g_dib = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &g_dibBits, NULL, 0);
    if (!g_memDC || !g_dib || !g_dibBits) {
        ovlog("[d3d] DIB olusturulamadi");
        return false;
    }
    SelectObject(g_memDC, g_dib);

    g_bw = w; g_bh = h;
    ovlog("[d3d] %dx%d (fmt=0x%08X) hazir", w, h, (unsigned)fmt);
    return true;
}

/* ============================================================
   FAZ 2-9: SANAL IMLEC + GIRDI
   ============================================================ */
static void feed_input()
{
    ImGuiIO& io = ImGui::GetIO();

    /* her karede oyunun kirpmasini birak (9) */
    ClipCursor(NULL);

    if (g_open) {
        RECT rc;
        if (GetClientRect(g_ov, &rc)) {
            const float cw = (float)rc.right, ch = (float)rc.bottom;
            const float cx = cw * 0.5f, cy = ch * 0.5f;
            if (!g_vcurInit) { g_vcur = ImVec2(cx, cy); g_vcurInit = true; }

            POINT p;
            if (GetCursorPos(&p)) {
                ScreenToClient(g_ov, &p);
                g_vcur.x += (float)p.x - cx;      /* merkezden sapma */
                g_vcur.y += (float)p.y - cy;
                g_vcur.x = ImClamp(g_vcur.x, 0.f, cw);   /* istemciye sikistir */
                g_vcur.y = ImClamp(g_vcur.y, 0.f, ch);
                POINT b;
                b.x = (LONG)cx; b.y = (LONG)cy;
                ClientToScreen(g_ov, &b);
                SetCursorPos(b.x, b.y);            /* merkeze geri cek */
            }
            io.AddMousePosEvent(g_vcur.x, g_vcur.y);

            /* kanit: imleç akisi (5 sn'de bir) */
            {
                static ULONGLONG lastInp = 0;
                ULONGLONG n2 = GetTickCount64();
                if (n2 - lastInp >= 5000) {
                    lastInp = n2;
                    ovlog("[inp] menu acik vcur=%.0f,%.0f (merkez %.0f,%.0f)",
                          g_vcur.x, g_vcur.y, cx, cy);
                }
            }
        }
    } else {
        if (g_vcurInit) {                          /* madde 11 */
            g_vcurInit = false;
            g_vcur = ImVec2(0, 0);
        }
        POINT p;
        if (GetCursorPos(&p)) {
            ScreenToClient(g_ov, &p);
            io.AddMousePosEvent((float)p.x, (float)p.y);
        }
    }

    io.AddMouseButtonEvent(0, (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
    io.AddMouseButtonEvent(1, (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0);

    /* madde 8: menu ACIKKEN OS imlecini gizle, ImGui (sanal) cizer;
       menu KAPALIYKEN oyun kendi imlecini yonetir. */
    io.MouseDrawCursor = g_open;
    ::SetCursor(g_open ? NULL : LoadCursorW(NULL, (LPCWSTR)IDC_ARROW));
}

/* madde 10: menu durumuna gore WS_EX_TRANSPARENT */
static void apply_transparent()
{
    LONG_PTR ex = GetWindowLongPtrW(g_ov, GWL_EXSTYLE);
    const bool want = !g_open;    /* menu kapali -> TRANSPARENT (tiklama oyuna) */
    const bool have = (ex & WS_EX_TRANSPARENT) != 0;
    if (want != have) {
        if (want) ex |= WS_EX_TRANSPARENT;
        else      ex &= ~WS_EX_TRANSPARENT;
        SetWindowLongPtrW(g_ov, GWL_EXSTYLE, ex);
        ovlog("[ex] WS_EX_TRANSPARENT %s", want ? "EKLENDI" : "KALDIRILDI");
    }
}

/* ============================================================
   ANA KARE: hizalama + girdi + ImGui + DIB kopya + BitBlt
   ============================================================ */
/* perf biriktiricileri (frame asamalari -> [perf] satiri) */
static double g_pEsp = 0, g_pUi = 0, g_pGpu = 0, g_pCopy = 0, g_pBlt = 0;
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
    RECT rc;
    if (!GetClientRect(g_ov, &rc)) return;
    const int cw = rc.right, ch = rc.bottom;
    if (cw <= 0 || ch <= 0) return;

    /* 5 + 1d: boyut degistiyse Reset */
    if (cw != g_bw || ch != g_bh) {
        if (!d3d_resize(cw, ch)) return;
    }

    feed_input();                        /* FAZ 2 (9, 11) */
    apply_transparent();                 /* FAZ 2 (10) */

    /* INSERT: menu ac/kapa (FAZ 2 girdi testi; menu cizimi FAZ 7)
       0x8001 = basili VEYA "son cagridan beri basildi" (LSB): kisa
       bas-birak çiftleri tek karede yakalanir (48ms kare araliginda
       yalnizca 0x8000 ile kacirilirdi) */
    {
        static bool insWas = false;
        bool ins = (GetAsyncKeyState(VK_INSERT) & 0x8001) != 0;
        if (ins && !insWas) {
            g_open = !g_open;
            esp_fps_reset();   /* menu durumu degisti -> 10sn olcum penceresi yeniden */
            ovlog("[menu] %s (INSERT)", g_open ? "acildi" : "kapandi");
        }
        insWas = ins;
    }

    /* --- ImGui NewFrame (manuel io: Win32 backend kullanilmiyor) --- */
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)cw, (float)ch);
    ULONGLONG t = GetTickCount64();
    io.DeltaTime = g_tickLast ? (float)(t - g_tickLast) / 1000.0f : (1.0f / 60.0f);
    g_tickLast = t;

    double t0 = now_ms();
    esp_frame(g_pid, g_open);            /* FAZ 5: tarama + fps logu */
    double t1 = now_ms();

    ImGui_ImplDX9_NewFrame();
    ImGui::NewFrame();
    esp_draw();                          /* FAZ 5: kutu/mesafe/snapline */
    /* FAZ 7: menü burada cizilir */
    ImGui::EndFrame();
    ImGui::Render();
    double t2 = now_ms();

    /* --- DX9 offscreen: clear (saf siyah = colorkey saydam) + ciz --- */
    g_dev->Clear(0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
    g_dev->BeginScene();
    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
    g_dev->EndScene();
    double t3 = now_ms();

    /* --- backbuffer -> sistem surface -> DIB --- */
    IDirect3DSurface9* rt = NULL;
    if (SUCCEEDED(g_dev->GetRenderTarget(0, &rt)) && rt) {
        if (SUCCEEDED(g_dev->GetRenderTargetData(rt, g_sysSurf))) {
            D3DLOCKED_RECT lr;
            if (SUCCEEDED(g_sysSurf->LockRect(&lr, NULL, D3DLOCK_READONLY))) {
                BYTE* dst = (BYTE*)g_dibBits;
                const BYTE* src = (const BYTE*)lr.pBits;
                const int row = g_bw * 4;
                for (int y = 0; y < g_bh; y++)
                    memcpy(dst + y * row, src + y * lr.Pitch, row);
                g_sysSurf->UnlockRect();
                double t4 = now_ms();
                InvalidateRect(g_ov, NULL, FALSE);
                UpdateWindow(g_ov);      /* WM_PAINT -> BitBlt */
                double t5 = now_ms();
                g_pEsp  += t1 - t0;
                g_pUi   += t2 - t1;
                g_pGpu  += t3 - t2;
                g_pCopy += t4 - t3;
                g_pBlt  += t5 - t4;
                g_pN++;
            }
        }
        rt->Release();
    }
}

/* WM_PAINT: DIB -> pencere (renk anahtari saydam birakir) */
static void paint(HDC dc)
{
    if (g_memDC && g_bw > 0)
        BitBlt(dc, 0, 0, g_bw, g_bh, g_memDC, 0, 0, SRCCOPY);
}

static LRESULT __stdcall wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        paint(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_NCHITTEST:
        /* menu KAPALI: tiklama alttaki oyuna (WS_EX_TRANSPARENT ile birlikte);
           menu ACIK: overlay alir -> oyun mouse mesaji gormez, kamera durur */
        return g_open ? HTCLIENT : HTTRANSPARENT;
    }
    return DefWindowProcW(h, m, w, l);
}

int APIENTRY wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR cmd, int)
{
    /* PER_MONITOR_AWARE_V2 (4) - pencere olcumunden ONCE */
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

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
        ovlog("[hata] surucu acilamadi (kod=1)"); return 1;
    }

    /* --- oyun process handle (3d) --- */
    g_game = OpenProcess(SYNCHRONIZE, FALSE, g_pid);
    if (!g_game) { ovlog("[hata] oyun handle alinamadi (kod=1)"); return 1; }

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

    /* --- 4/1c: overlay penceresi --- */
    g_ov = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW |
                           WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                           OVN, L"", WS_POPUP,
                           0, 0, 0, 0, g_owner, NULL, hInst, NULL);
    if (!g_ov) { ovlog("[hata] overlay pencere (kod=1)"); return 1; }

    /* TANI Adim 2: saydamligi KAPAT - LWA_COLORKEY yerine tam opaklik.
       Eger siyah dikdorgtun ekranda gorunuyorsa render + konum saglam,
       sorun renk anahtarinda (Adim 5'te geri alinacak). */
    if (!SetLayeredWindowAttributes(g_ov, 0, 255, LWA_ALPHA))
        ovlog("[uyari] LWA_ALPHA kurulamadi err=%lu", GetLastError());
    else
        ovlog("[tani] Adim2 LWA_ALPHA aktif (colorkey kapali) - zemin opak");

    /* --- DX9 + ImGui (FAZ 2) --- */
    if (!d3d_init()) { ovlog("[hata] d3d/imgui init (kod=1)"); return 1; }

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

    /* ================= ANA DONGU (5, 1d, 1e, 3d) ================= */
    for (;;) {
        ULONGLONG tIter = GetTickCount64();      /* perf: dongu basi */
        if (WaitForSingleObject(g_game, 0) != WAIT_TIMEOUT) {   /* 3d */
            ovlog("[cikis] oyun kapandi - handle birakildi");
            break;
        }

        if (!g_ghwnd || !IsWindow(g_ghwnd)) {
            g_ghwnd = find_game_wnd(g_pid);
            if (!g_ghwnd) { Sleep(200); continue; }
            ovlog("[wnd] oyun penceresi bulundu %p", g_ghwnd);
        }

        /* 5 + 1d: her karede GetClientRect + ClientToScreen + MoveWindow */
        RECT rc;
        if (GetClientRect(g_ghwnd, &rc)) {
            POINT tl = { rc.left, rc.top };
            ClientToScreen(g_ghwnd, &tl);
            int w = rc.right - rc.left, h = rc.bottom - rc.top;
            if (w > 0 && h > 0) {
                RECT cur;
                GetWindowRect(g_ov, &cur);
                if (cur.left != tl.x || cur.top != tl.y ||
                    (cur.right - cur.left) != w || (cur.bottom - cur.top) != h)
                    MoveWindow(g_ov, tl.x, tl.y, w, h, TRUE);
            }
        }

        /* 1e (GUNCEL): gizleme foreground'a bagli DEGIL - masaustunde baska
           pencereler (Discord/Chrome) one cikabilir, oyun arka planda kalabilir.
           Gizleme yalnizca: oyun ikon durumunda VEYA oyun penceresi gorunur
           degilse. Menu ACIKKEN hic gizlenmez (overlay NOACTIVATE). */
        bool icon = IsIconic(g_ghwnd);
        bool wndV = IsWindowVisible(g_ghwnd);
        bool show;
        const char* why;
        if (g_open)      { show = true;  why = "menu";   }
        else if (icon)   { show = false; why = "iconic"; }
        else if (!wndV)  { show = false; why = "wnd";    }
        else             { show = true;  why = "show";   }
        if (show != g_vis) {
            if (show) {
                /* z-order: SW_HIDE/SW_SHOWNA sonrasi geriye dusmesin ->
                   ONCE topmost ol, SONRA goster */
                SetWindowPos(g_ov, HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                ShowWindow(g_ov, SW_SHOWNA);
            } else {
                ShowWindow(g_ov, SW_HIDE);
            }
            g_vis = show;
            ovlog("[vis] -> %d sebep=%s", show ? 1 : 0, why);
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

        ULONGLONG tFrame0 = GetTickCount64();
        if (g_vis) frame();     /* FAZ 1+2 karesi */
        ULONGLONG tFrame1 = GetTickCount64();

        ULONGLONG tFlush0 = GetTickCount64();
        DwmFlush();             /* 5: vsync senkronu */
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
                          "esp=%.1f ui=%.1f gpu=%.1f kopya=%.1f blt=%.1f",
                          pLoop / pN, pFrame / pN, pFlush / pN, pN,
                          g_pEsp / n, g_pUi / n, g_pGpu / n, g_pCopy / n, g_pBlt / n);
                    pT0 = 0; pLoop = pFrame = pFlush = 0; pN = 0;
                    g_pEsp = g_pUi = g_pGpu = g_pCopy = g_pBlt = 0; g_pN = 0;
                }
            } else {
                pT0 = 0; pLoop = pFrame = pFlush = 0; pN = 0;
            }
        }
    }

    /* --- temizlik (3c: handle birak) --- */
    if (g_dev)   ImGui_ImplDX9_Shutdown();
    ImGui::DestroyContext();
    if (g_sysSurf) g_sysSurf->Release();
    if (g_memDC && g_dib) SelectObject(g_memDC, g_oldBmp);
    if (g_dib)    DeleteObject(g_dib);
    if (g_memDC)  DeleteDC(g_memDC);
    if (g_dev)    g_dev->Release();
    if (g_d3d)    g_d3d->Release();
    if (g_ov)     DestroyWindow(g_ov);
    if (g_owner)  DestroyWindow(g_owner);
    if (g_game)   CloseHandle(g_game);
    if (g_drv != INVALID_HANDLE_VALUE) CloseHandle(g_drv);
    ovlog("[cikis] overlay kapandi (kod=0)");
    return 0;
}
