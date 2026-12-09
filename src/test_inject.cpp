/* ============================================================
   loader.exe - DIS MIMARI REPL (FAZ 3)
   src/test_inject.cpp YENIDEN YAZILDI (eski injector old/ 'ta).

   13 Komutlar: drv load|unload, pid, scan, inject, eject, status,
      quit. Komut YOKSA help. Tek satirlar sonuc; hata kodlari
      README ile ayni: 0 basarili, 1 hata (surucu/enjeksiyon),
      2 durum yok (oyun/cihaz yok).
   14 inject = overlay.exe --pid N baslat.
      eject   = sureci kapat, surucu handle'i birakir.
   15 shared_ctl (Local\zula_ctl): overlay YAZAR (pid, acknexBase,
      resolvedFields, entityCount, status, log), loader OKUR ve
      ZF_REQ_* yazar.
   3a --quiet (VARSAYILAN): konsolu gizle (GetConsoleWindow SW_HIDE),
      overlay'i baslat, kendi kendine cik. Loader arkada kalmaz.
   3b --console: REPL (sadece gelistirme).
   3c surucu handle'ini OVERLAY kendisi acar; loader ciksa da
      cihaz acik kalir.
   ============================================================ */
#include <Windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdint>

#include "shared.h"
        /* IOCTL kodlari + ZULA_GET_MODULE */
#include "shared_ctl.h"
        /* Local\zula_ctl sozlesmesi (15) */

/* ================= yardimcilar ================= */

static void quiet_log(const char* s)
{
    FILE* f = fopen("C:\\zula\\inject.log", "a");
    if (f) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(f, "[%02d:%02d:%02d] %s\n", t.wHour, t.wMinute, t.wSecond, s);
        fclose(f);
    }
}

static HANDLE drv_open()
{
    HANDLE h = CreateFileA(ZULA_WIN32_NAME, GENERIC_READ | GENERIC_WRITE,
                           0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        h = CreateFileA(ZULA_GLOBAL_NAME, GENERIC_READ | GENERIC_WRITE,
                        0, NULL, OPEN_EXISTING, 0, NULL);
    return h;
}

static DWORD pid_find()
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

/* ZF_* istegini loader YAZAR (15); overlay isler */
static void req_write(uint32_t bit)
{
    HANDLE m = OpenFileMappingW(FILE_MAP_WRITE, FALSE, ZCTL_NAME);
    if (!m) return;
    Zctl* z = (Zctl*)MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, sizeof(Zctl));
    if (z && z->magic == ZCTL_MAGIC && z->ver == ZCTL_VER)
        z->flags |= bit;
    if (z) UnmapViewOfFile(z);
    CloseHandle(m);
}

/* ================= komutlar (13) ================= */

/* pid: oyun pid'ini tek satir yaz */
static int cmd_pid(bool quiet)
{
    DWORD p = pid_find();
    char b[128];
    if (!p) {
        snprintf(b, sizeof(b), "YOK oyun pid yok (kod=2)");
        printf("%s\n", b);
        if (quiet) quiet_log(b);
        return 2;
    }
    snprintf(b, sizeof(b), "OK pid=%lu", p);
    printf("%s\n", b);
    if (quiet) quiet_log(b);
    return 0;
}

/* scan: GET_MODULE ile acknex.dll tabani (13/15-17) */
static int cmd_scan(bool quiet)
{
    DWORD p = pid_find();
    char b[256];
    if (!p) {
        snprintf(b, sizeof(b), "YOK oyun pid yok (kod=2)");
        printf("%s\n", b);
        if (quiet) quiet_log(b);
        return 2;
    }
    HANDLE h = drv_open();
    if (h == INVALID_HANDLE_VALUE) {
        snprintf(b, sizeof(b), "HATA surucu acilamadi (kod=1)");
        printf("%s\n", b);
        if (quiet) quiet_log(b);
        return 1;
    }
    ZULA_GET_MODULE gm;
    memset(&gm, 0, sizeof(gm));
    gm.Pid = p;
    wcscpy_s(gm.ModuleName, L"acknex.dll");
    DWORD ret = 0;
    BOOL ok = DeviceIoControl(h, IOCTL_ZULA_GET_MODULE,
                              &gm, sizeof(gm), &gm, sizeof(gm), &ret, NULL);
    CloseHandle(h);
    if (!ok || gm.Base == 0) {
        snprintf(b, sizeof(b), "YOK acknex.dll bulunamadi (kod=2)");
        printf("%s\n", b);
        if (quiet) quiet_log(b);
        return 2;
    }
    snprintf(b, sizeof(b), "OK acknex.dll base=0x%llX size=0x%llX",
             (unsigned long long)gm.Base, (unsigned long long)gm.Size);
    printf("%s\n", b);
    if (quiet) quiet_log(b);
    return 0;
}

/* inject: overlay.exe --pid N baslat (14) */
static int cmd_inject(DWORD pid, bool quiet)
{
    char exe[MAX_PATH] = { 0 };
    char self[MAX_PATH] = { 0 };
    GetModuleFileNameA(NULL, self, MAX_PATH);
    char* slash = strrchr(self, '\\');
    if (slash) *slash = 0;

    /* once kendi yaninda (ZulaHelper 1f), sonra C:\zula */
    const char* cands[4];
    char c1[MAX_PATH], c2[MAX_PATH];
    snprintf(c1, sizeof(c1), "%s\\ZulaHelper.exe", self);
    snprintf(c2, sizeof(c2), "%s\\overlay.exe", self);
    cands[0] = c1;
    cands[1] = c2;
    cands[2] = "C:\\zula\\ZulaHelper.exe";
    cands[3] = "C:\\zula\\overlay.exe";
    for (int i = 0; i < 4; i++) {
        DWORD a = GetFileAttributesA(cands[i]);
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) {
            snprintf(exe, sizeof(exe), "%s", cands[i]);
            break;
        }
    }
    char b[256];
    if (!exe[0]) {
        snprintf(b, sizeof(b), "HATA overlay.exe bulunamadi (kod=1)");
        printf("%s\n", b);
        if (quiet) quiet_log(b);
        return 1;
    }

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "\"%s\" --pid %lu", exe, pid);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        snprintf(b, sizeof(b), "HATA overlay baslatilamadi err=%lu (kod=1)",
                 GetLastError());
        printf("%s\n", b);
        if (quiet) quiet_log(b);
        return 1;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    snprintf(b, sizeof(b), "OK inject: %s --pid %lu (overlay pid=%lu)",
             exe, pid, pi.dwProcessId);
    printf("%s\n", b);
    if (quiet) quiet_log(b);
    return 0;
}

/* eject: ZF_REQ_EJECT yaz + sureci kapat (14/15) */
static int cmd_eject(bool quiet)
{
    req_write(ZF_REQ_EJECT);              /* overlay temiz kapansin */
    Sleep(150);

    int found = 0, killed = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe;
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                if (_wcsicmp(pe.szExeFile, L"ZulaHelper.exe") == 0 ||
                    _wcsicmp(pe.szExeFile, L"overlay.exe") == 0) {
                    found++;
                    HANDLE hp = OpenProcess(PROCESS_TERMINATE, FALSE,
                                            pe.th32ProcessID);
                    if (hp) {
                        if (TerminateProcess(hp, 0)) killed++;
                        CloseHandle(hp);
                    }
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }
    char b[256];
    if (!found) {
        snprintf(b, sizeof(b), "YOK eject edilecek surec yok (kod=2)");
        printf("%s\n", b);
        if (quiet) quiet_log(b);
        return 2;
    }
    snprintf(b, sizeof(b), "OK eject: %d surec bulundu %d kapatildi", found, killed);
    printf("%s\n", b);
    if (quiet) quiet_log(b);
    return 0;
}

/* status: shared_ctl OKU (15) */
static int cmd_status(bool quiet)
{
    char b[320];
    HANDLE m = OpenFileMappingW(FILE_MAP_READ, FALSE, ZCTL_NAME);
    if (!m) {
        snprintf(b, sizeof(b), "YOK overlay bagli degil - halka yok (kod=2)");
        printf("%s\n", b);
        if (quiet) quiet_log(b);
        return 2;
    }
    Zctl* z = (Zctl*)MapViewOfFile(m, FILE_MAP_READ, 0, 0, sizeof(Zctl));
    if (!z) {
        CloseHandle(m);
        snprintf(b, sizeof(b), "HATA halka goruntulenemedi (kod=1)");
        printf("%s\n", b);
        if (quiet) quiet_log(b);
        return 1;
    }
    if (z->magic != ZCTL_MAGIC || z->ver != ZCTL_VER) {
        snprintf(b, sizeof(b), "HATA sozlesme uyumsuz magic=0x%08X ver=%u (kod=1)",
                 z->magic, z->ver);
        UnmapViewOfFile(z);
        CloseHandle(m);
        printf("%s\n", b);
        if (quiet) quiet_log(b);
        return 1;
    }
    snprintf(b, sizeof(b),
             "OK pid=%u base=0x%llX anchor=0x%llX fields=%u ent=%u flags=0x%X status=%s",
             z->pid, (unsigned long long)z->acknexBase,
             (unsigned long long)z->viewAnchor,
             z->resolvedFields, z->entityCount, z->flags, z->status);
    UnmapViewOfFile(z);
    CloseHandle(m);
    printf("%s\n", b);
    if (quiet) quiet_log(b);
    return 0;
}

/* drv load|unload */
static int cmd_drv(bool load, bool quiet)
{
    char b[256];
    if (load) {
        HANDLE h = drv_open();
        if (h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
            snprintf(b, sizeof(b), "OK surucu zaten yuklu (kod=0)");
            printf("%s\n", b);
            if (quiet) quiet_log(b);
            return 0;
        }
        int rc = system("sc start zuladrv2 >nul 2>&1");
        (void)rc;
        h = drv_open();
        if (h == INVALID_HANDLE_VALUE) {
            snprintf(b, sizeof(b), "HATA surucu yuklenemedi - run_map.bat gerekli (kod=1)");
            printf("%s\n", b);
            if (quiet) quiet_log(b);
            return 1;
        }
        CloseHandle(h);
        snprintf(b, sizeof(b), "OK surucu yuklendi (kod=0)");
        printf("%s\n", b);
        if (quiet) quiet_log(b);
        return 0;
    }
    /* unload: IOCTL UNLOAD + sc stop (3c: overlay handle'i ayrica acik) */
    HANDLE h = drv_open();
    if (h != INVALID_HANDLE_VALUE) {
        DWORD ret = 0;
        DeviceIoControl(h, IOCTL_ZULA_UNLOAD, NULL, 0, NULL, 0, &ret, NULL);
        CloseHandle(h);
    }
    int rc = system("sc stop zuladrv2 >nul 2>&1");
    (void)rc;
    snprintf(b, sizeof(b), "OK surucu indirme istendi (kod=0)");
    printf("%s\n", b);
    if (quiet) quiet_log(b);
    return 0;
}

/* ================= help (13: komut yoksa help) ================= */
static void help()
{
    puts("komutlar: drv load|unload, pid, scan, inject, eject, status, quit");
    puts("kullanim: loader.exe (--quiet varsayilan | --console [komut])");
    puts("hata kodlari: 0=basarili 1=hata 2=durum yok");
}

/* ================= REPL (--console) ================= */
static int run_cmd(char* line, bool* quit)
{
    *quit = false;
    /* trim */
    char* s = line;
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' '))
        s[--n] = 0;
    if (!*s) { help(); return 0; }

    char cmd[32] = { 0 };
    char arg[64] = { 0 };
    sscanf(s, "%31s %63s", cmd, arg);

    if (_stricmp(cmd, "quit") == 0 || _stricmp(cmd, "q") == 0) {
        *quit = true;
        puts("OK cikis (kod=0)");
        return 0;
    }
    if (_stricmp(cmd, "help") == 0 || _stricmp(cmd, "?") == 0) { help(); return 0; }
    if (_stricmp(cmd, "pid") == 0)   return cmd_pid(false);
    if (_stricmp(cmd, "scan") == 0)  return cmd_scan(false);
    if (_stricmp(cmd, "status") == 0) return cmd_status(false);
    if (_stricmp(cmd, "inject") == 0) {
        DWORD p = pid_find();
        if (!p) { puts("YOK oyun pid yok (kod=2)"); return 2; }
        return cmd_inject(p, false);
    }
    if (_stricmp(cmd, "eject") == 0) return cmd_eject(false);
    if (_stricmp(cmd, "drv") == 0) {
        if (_stricmp(arg, "load") == 0)   return cmd_drv(true, false);
        if (_stricmp(arg, "unload") == 0) return cmd_drv(false, false);
        puts("HATA drv load|unload gerekli (kod=1)");
        return 1;
    }
    printf("HATA bilinmeyen komut: %s (kod=1)\n", cmd);
    help();
    return 1;
}

static int repl()
{
    puts("loader.exe REPL - komut: drv load|unload, pid, scan, inject, eject, status, quit");
    char line[256];
    int  last = 0;
    for (;;) {
        fputs("zula> ", stdout);
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) break;
        bool q = false;
        last = run_cmd(line, &q);
        if (q) break;
    }
    return last;
}

/* ================= main ================= */
int main(int argc, char** argv)
{
    bool console = false;
    bool quietFlag = false;
    int  cmdArgc = 0;
    char* cmdArgv[8] = { 0 };

    for (int i = 1; i < argc; i++) {
        if (_stricmp(argv[i], "--console") == 0) console = true;
        else if (_stricmp(argv[i], "--quiet") == 0) quietFlag = true;
        else {
            if (cmdArgc < 8) cmdArgv[cmdArgc++] = argv[i];
        }
    }
    (void)quietFlag;

    /* 3b: VARSAYILAN quiet - konsol gizle, overlay baslat, cik */
    if (!console) {
        ShowWindow(GetConsoleWindow(), SW_HIDE);   /* 3a */
        DWORD p = pid_find();
        if (!p) { quiet_log("YOK oyun pid yok (kod=2)"); return 2; }
        return cmd_inject(p, true);
    }

    /* --console [komut]: tek komut veya REPL */
    if (cmdArgc > 0) {
        char line[256] = { 0 };
        size_t off = 0;
        for (int i = 0; i < cmdArgc; i++) {
            size_t l = strlen(cmdArgv[i]);
            if (off + l + 2 >= sizeof(line)) break;
            memcpy(line + off, cmdArgv[i], l);
            off += l;
            line[off++] = ' ';
        }
        line[off] = 0;
        bool q = false;
        return run_cmd(line, &q);
    }
    return repl();
}
