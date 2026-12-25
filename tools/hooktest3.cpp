/* hooktest3.exe - BlockInput(TRUE) acikken WH_MOUSE_LL hook'unun
   hala olay alip almadigini olcer.
   Basarili olursa: menu acikken BlockInput ile oyuna girdi gitmez,
   hook'tan gelen mutlak konumlarla menu imleci beslenebilir.
   C:\zula\hooktest3.log */
#include <Windows.h>
#include <cstdio>

static FILE* g_f = nullptr;
static LONG  g_moves = 0;
static LONG  g_btns  = 0;

static LRESULT CALLBACK hook(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION) {
        if (wp == WM_MOUSEMOVE) {
            InterlockedIncrement(&g_moves);
        } else {
            LONG n = InterlockedIncrement(&g_btns);
            if (g_f) { fprintf(g_f, "btn wp=0x%04X (n=%ld)\n", (unsigned)wp, n); fflush(g_f); }
        }
        return 1;   /* yut */
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

int APIENTRY wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
    g_f = fopen("C:\\zula\\hooktest3.log", "w");
    HHOOK h = SetWindowsHookExW(WH_MOUSE_LL, hook, GetModuleHandleW(nullptr), 0);

    SetLastError(0);
    BOOL b = BlockInput(TRUE);
    DWORD e = GetLastError();
    if (g_f) {
        fprintf(g_f, "hook=%p block=%d err=%lu\n", h, b ? 1 : 0, (unsigned long)e);
        fflush(g_f);
    }

    MessageBeep(0xFFFFFFFF);
    MessageBeep(0xFFFFFFFF);

    MSG m;
    ULONGLONG t0 = GetTickCount64();
    POINT last = { 0, 0 };
    LONG posChanges = 0;
    GetCursorPos(&last);
    while (GetTickCount64() - t0 < 12000) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        POINT p;
        if (GetCursorPos(&p)) {
            if (p.x != last.x || p.y != last.y) {
                posChanges++;
                last = p;
            }
        }
        Sleep(5);
    }

    BlockInput(FALSE);
    if (h) UnhookWindowsHookEx(h);
    if (g_f) {
        fprintf(g_f, "moves=%ld btns=%ld posChanges=%ld bitti\n",
                g_moves, g_btns, posChanges);
        fflush(g_f);
        fclose(g_f);
    }
    MessageBeep(0xFFFFFFFF);
    return 0;
}
