/* hooktest.exe - LL fare hook'unun gercekten yutup yutmadigini kanitlar.
   Calisinca 2 bip: 15 sn boyunca TUM fare girdisi yutulur.
   C:\zula\hooktest.log : hangi olaylar geldi / kac hareket yutuldu. */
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

int wmain()
{
    g_f = fopen("C:\\zula\\hooktest.log", "w");
    HHOOK h = SetWindowsHookExW(WH_MOUSE_LL, hook, GetModuleHandleW(nullptr), 0);
    if (g_f) { fprintf(g_f, "hook=%p exe=%ls\n", h, __wargv[0]); fflush(g_f); }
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
        fprintf(g_f, "moves=%ld bitti (15 sn)\n", g_moves);
        fflush(g_f);
        fclose(g_f);
    }
    MessageBeep(0xFFFFFFFF);
    return 0;
}
