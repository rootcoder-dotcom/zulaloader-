/* hooktest2.exe - pencere ACmaz (odak calinmaz). 15 sn TUM fare girdisini
   yutar. C:\zula\hooktest.log: fg pencere + yutulan olaylar. */
#include <Windows.h>
#include <cstdio>

static FILE* g_f = nullptr;
static LONG  g_moves = 0;

static LRESULT CALLBACK hook(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION) {
        if (wp == WM_MOUSEMOVE) {
            InterlockedIncrement(&g_moves);
        } else {
            if (g_f) { fprintf(g_f, "btn wp=0x%04X\n", (unsigned)wp); fflush(g_f); }
        }
        return 1;   /* yut */
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

int APIENTRY wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
    g_f = fopen("C:\\zula\\hooktest.log", "w");
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    wchar_t cls[64] = L"?";
    if (fg) GetClassNameW(fg, cls, 63);
    char cs[64] = "?";
    WideCharToMultiByte(CP_UTF8, 0, cls, -1, cs, sizeof(cs), nullptr, nullptr);

    HHOOK h = SetWindowsHookExW(WH_MOUSE_LL, hook, GetModuleHandleW(nullptr), 0);
    if (g_f) {
        fprintf(g_f, "hook=%p fg=%p fgpid=%lu fgcls=%s\n", h, fg,
                (unsigned long)pid, cs);
        fflush(g_f);
    }
    MessageBeep(0xFFFFFFFF);
    MessageBeep(0xFFFFFFFF);

    MSG m;
    ULONGLONG t0 = GetTickCount64();
    while (GetTickCount64() - t0 < 15000) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        Sleep(5);
    }
    if (h) UnhookWindowsHookEx(h);
    if (g_f) {
        HWND fg2 = GetForegroundWindow();
        DWORD pid2 = 0;
        if (fg2) GetWindowThreadProcessId(fg2, &pid2);
        fprintf(g_f, "moves=%ld fgSon=%p fgpidSon=%lu bitti\n", g_moves, fg2,
                (unsigned long)pid2);
        fflush(g_f);
        fclose(g_f);
    }
    MessageBeep(0xFFFFFFFF);
    return 0;
}
