/* ============================================================
   loader.exe - FAZ 0 LOADER (pd3ddev kapisi)

   VARSAYILAN (FAZ 0) akis:
     1. \\.\zuladrv2 acilana kadar bekle ("driver not ready.").
     2. zula.exe PID'i bulunana kadar bekle ("game waiting.").
     3. GET_MODULE ile acknex.dll tabanini al. Yoksa 2 dondur.
     4. 200 ms'de bir base+0x251770+0xA9C okuyarak pd3ddev bekle.
        pd3ddev != 0 gorulunce enjekte et.
     5. MANUAL_MAP: ALLOC -> WRITE (256 KB parcali) -> MANUAL_MAP
        -> CREATE_THREAD. Basarida kapan (--auto) veya ENTER bekle.
     6. modul >= 40 && d3d9 yok kosulu KALDIRILDI. d3d9 bekleme KALDIRILDI.
     7. overlay.exe baslatan cmd_inject KALDIRILDI.
     8. --pid N yolu: oyun arama atlanir, kapi ayni (GET_MODULE + pd3ddev).
     9. --auto: kapan (pencere/konsol YOK); inject.log yazar.

   REPL --console: drv load|unload, pid, scan, inject (artik mmap),
        eject, status, quit.

   Kanal: shared_ctl (Local\zula_ctl) - cheat32.dll okur/yazar;
   loader ZF_REQ_* yazar.
   ============================================================ */
#include <Windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdarg>
#include <cstdint>

#include "shared.h"
#include "shared_ctl.h"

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

static void say(const char* fmt, ...)
{
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    fputs(b, stdout);
    fputc('\n', stdout);
    fflush(stdout);
    quiet_log(b);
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

static DWORD pid_find_any()
{
    DWORD hit = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"zula.exe") == 0) { hit = pe.th32ProcessID; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return hit;
}

static DWORD pid_find()
{
    DWORD hit = 0; int n = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe; pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"zula.exe") == 0) { hit = pe.th32ProcessID; n++; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return (n == 1) ? hit : 0;
}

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

/* ================= DLL dosyasini oku ================= */
static bool dll_load(const char* path, BYTE** out, size_t* outSize)
{
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);
    if (sz <= 0 || sz > 32 * 1024 * 1024) { fclose(f); return false; }
    BYTE* buf = (BYTE*)malloc((size_t)sz);
    if (!buf) { fclose(f); return false; }
    if ((long)fread(buf, 1, sz, f) != sz) { free(buf); fclose(f); return false; }
    fclose(f);
    *out = buf;
    *outSize = (size_t)sz;
    return true;
}

/* ================= MANUAL MAP (FAZ 0.5) =================
   ALLOC -> WRITE (256 KB parcali) -> MANUAL_MAP -> CREATE_THREAD.
   Donus: 0 basarili, 1 IOCTL hatasi, 2 dosya yok. */
#define CHUNK (256 * 1024)

static int do_mmap(HANDLE drv, DWORD pid, const char* dllPath, bool quiet)
{
    char b[256];

    BYTE* buf = NULL;
    size_t sz = 0;
    if (!dll_load(dllPath, &buf, &sz)) {
        snprintf(b, sizeof(b), "HATA dll okunamadi: %s (kod=2)", dllPath);
        printf("%s\n", b); if (quiet) quiet_log(b);
        return 2;
    }

    /* ALLOC */
    ZULA_ALLOC_MEMORY am;
    memset(&am, 0, sizeof(am));
    am.Pid        = pid;
    am.Size       = sz;
    am.Protection = PAGE_EXECUTE_READWRITE;
    DWORD ret = 0;
    if (!DeviceIoControl(drv, IOCTL_ZULA_ALLOC_MEMORY,
                         &am, sizeof(am), &am, sizeof(am), &ret, NULL) || !am.Address) {
        free(buf);
        snprintf(b, sizeof(b), "HATA ALLOC basarisiz (kod=1)");
        printf("%s\n", b); if (quiet) quiet_log(b);
        return 1;
    }
    snprintf(b, sizeof(b), "ALLOC: 0x%llX boyut=%zu",
             (unsigned long long)am.Address, sz);
    if (quiet) quiet_log(b); else puts(b);

    /* WRITE: 256 KB parcali */
    size_t written = 0;
    while (written < sz) {
        size_t chunk = sz - written;
        if (chunk > CHUNK) chunk = CHUNK;

        size_t total = FIELD_OFFSET(ZULA_WRITE_MEMORY, Data) + chunk;
        ZULA_WRITE_MEMORY* wm = (ZULA_WRITE_MEMORY*)malloc(total);
        if (!wm) { free(buf); return 1; }
        memset(wm, 0, total);
        wm->Pid     = pid;
        wm->Address = am.Address + written;
        wm->Size    = chunk;
        memcpy(wm->Data, buf + written, chunk);

        DWORD r2 = 0;
        BOOL ok = DeviceIoControl(drv, IOCTL_ZULA_WRITE_MEMORY,
                                  wm, (DWORD)total, wm, (DWORD)total, &r2, NULL);
        free(wm);
        if (!ok) {
            free(buf);
            snprintf(b, sizeof(b), "HATA WRITE @+%zu basarisiz (kod=1)", written);
            printf("%s\n", b); if (quiet) quiet_log(b);
            return 1;
        }
        written += chunk;
    }
    free(buf);
    snprintf(b, sizeof(b), "WRITE: %zu bayt yazildi", sz);
    if (quiet) quiet_log(b); else puts(b);

    /* MANUAL_MAP */
    ZULA_MANUAL_MAP mm;
    memset(&mm, 0, sizeof(mm));
    mm.Pid      = pid;
    mm.DataVa   = am.Address;
    mm.DataSize = sz;
    wcsncpy_s(mm.ModuleName, L"cheat32.dll", _TRUNCATE);
    ret = 0;
    if (!DeviceIoControl(drv, IOCTL_ZULA_MANUAL_MAP_DLL,
                         &mm, sizeof(mm), &mm, sizeof(mm), &ret, NULL) || !mm.Base) {
        snprintf(b, sizeof(b), "HATA MANUAL_MAP basarisiz (kod=1)");
        printf("%s\n", b); if (quiet) quiet_log(b);
        return 1;
    }
    snprintf(b, sizeof(b), "MMAP: base=0x%llX entry=0x%llX size=%llu",
             (unsigned long long)mm.Base,
             (unsigned long long)mm.Entry,
             (unsigned long long)mm.ImageSize);
    if (quiet) quiet_log(b); else puts(b);

    /* CREATE_THREAD: entry point'i calistir */
    ZULA_CREATE_THREAD ct;
    memset(&ct, 0, sizeof(ct));
    ct.Pid   = pid;
    ct.Start = mm.Entry;
    ct.Parameter = 0;
    ret = 0;
    if (!DeviceIoControl(drv, IOCTL_ZULA_CREATE_THREAD,
                         &ct, sizeof(ct), &ct, sizeof(ct), &ret, NULL)) {
        snprintf(b, sizeof(b), "HATA CREATE_THREAD basarisiz (kod=1)");
        printf("%s\n", b); if (quiet) quiet_log(b);
        return 1;
    }
    snprintf(b, sizeof(b), "OK mmap + thread basladi (DllMain cagriliyor)");
    printf("%s\n", b); if (quiet) quiet_log(b);
    return 0;
}

/* ================= FAZ 0 kapisi: pd3ddev bekle + enjekte et =================
   GET_MODULE ile acknex.dll tabanini al (yoksa 2).
   200 ms'de bir base+0x251770+0xA9C oku.
   pd3ddev != 0 gorulunce mmap et.
   maxWaitMs: 0 = sonsuz bekle. */
static int gate_inject(HANDLE drv, DWORD pid, const char* dllPath,
                       bool quiet, DWORD maxWaitMs)
{
    char b[256];

    /* GET_MODULE: acknex.dll */
    ZULA_GET_MODULE gm;
    memset(&gm, 0, sizeof(gm));
    gm.Pid = pid;
    wcsncpy_s(gm.ModuleName, L"acknex.dll", _TRUNCATE);
    DWORD ret = 0;
    if (!DeviceIoControl(drv, IOCTL_ZULA_GET_MODULE,
                         &gm, sizeof(gm), &gm, sizeof(gm), &ret, NULL) || !gm.Base) {
        snprintf(b, sizeof(b), "YOK acknex.dll bulunamadi (kod=2)");
        printf("%s\n", b); if (quiet) quiet_log(b);
        return 2;
    }
    snprintf(b, sizeof(b), "acknex.dll base=0x%llX", (unsigned long long)gm.Base);
    if (quiet) quiet_log(b); else puts(b);

    uint64_t evBase    = gm.Base + 0x251770;      /* ENGINE_VARS (00A4C000) */
    uint64_t pd3dAddr  = evBase  + 0xA9C;         /* pd3ddev slot */
    DWORD    t0        = GetTickCount();
    bool     printed   = false;

    for (;;) {
        /* pd3ddev oku: READ_MEMORY */
        uint32_t devPtr = 0;
        {
            size_t total = FIELD_OFFSET(ZULA_READ_MEMORY, Data) + 4;
            ZULA_READ_MEMORY* rm = (ZULA_READ_MEMORY*)malloc(total);
            if (!rm) return 1;
            memset(rm, 0, total);
            rm->Pid     = pid;
            rm->Address = pd3dAddr;
            rm->Size    = 4;
            DWORD r2 = 0;
            BOOL ok = DeviceIoControl(drv, IOCTL_ZULA_READ_MEMORY,
                                      rm, (DWORD)total, rm, (DWORD)total, &r2, NULL);
            if (ok && r2 >= total) memcpy(&devPtr, rm->Data, 4);
            free(rm);
        }

        if (devPtr) {
            snprintf(b, sizeof(b), "pd3ddev=0x%08X -> enjekte ediliyor...", devPtr);
            printf("%s\n", b); if (quiet) quiet_log(b);
            return do_mmap(drv, pid, dllPath, quiet);
        }

        if (!printed) {
            snprintf(b, sizeof(b), "pd3ddev=0 bekliyor (EV=0x%llX+0xA9C)...",
                     (unsigned long long)evBase);
            printf("%s\n", b); if (quiet) quiet_log(b);
            printed = true;
        }

        if (maxWaitMs && (GetTickCount() - t0) >= maxWaitMs) {
            snprintf(b, sizeof(b), "ZAMAN ASIMI pd3ddev hala 0 (kod=2)");
            printf("%s\n", b); if (quiet) quiet_log(b);
            return 2;
        }
        Sleep(200);
    }
}

/* ================= komutlar ================= */

static int cmd_pid(bool quiet)
{
    DWORD p = pid_find();
    char b[128];
    if (!p) { snprintf(b, sizeof(b), "YOK oyun pid yok (kod=2)"); }
    else     { snprintf(b, sizeof(b), "OK pid=%lu", p); }
    printf("%s\n", b); if (quiet) quiet_log(b);
    return p ? 0 : 2;
}

static int cmd_scan(bool quiet)
{
    DWORD p = pid_find();
    char b[256];
    if (!p) {
        snprintf(b, sizeof(b), "YOK oyun pid yok (kod=2)");
        printf("%s\n", b); if (quiet) quiet_log(b);
        return 2;
    }
    HANDLE h = drv_open();
    if (h == INVALID_HANDLE_VALUE) {
        snprintf(b, sizeof(b), "HATA surucu acilamadi (kod=1)");
        printf("%s\n", b); if (quiet) quiet_log(b);
        return 1;
    }
    ZULA_GET_MODULE gm;
    memset(&gm, 0, sizeof(gm));
    gm.Pid = p;
    wcsncpy_s(gm.ModuleName, L"acknex.dll", _TRUNCATE);
    DWORD ret = 0;
    BOOL ok = DeviceIoControl(h, IOCTL_ZULA_GET_MODULE,
                              &gm, sizeof(gm), &gm, sizeof(gm), &ret, NULL);
    CloseHandle(h);
    if (!ok || gm.Base == 0) {
        snprintf(b, sizeof(b), "YOK acknex.dll bulunamadi (kod=2)");
        printf("%s\n", b); if (quiet) quiet_log(b);
        return 2;
    }
    snprintf(b, sizeof(b), "OK acknex.dll base=0x%llX size=0x%llX",
             (unsigned long long)gm.Base, (unsigned long long)gm.Size);
    printf("%s\n", b); if (quiet) quiet_log(b);
    return 0;
}

/* inject: FAZ 0 kapisi - pd3ddev bekle + mmap */
static int cmd_inject(DWORD pid, bool quiet)
{
    /* dll yolu: loader'in yaninda, yoksa C:\zula\ */
    char dllPath[MAX_PATH] = { 0 };
    char self[MAX_PATH] = { 0 };
    GetModuleFileNameA(NULL, self, MAX_PATH);
    char* slash = strrchr(self, '\\');
    if (slash) *slash = 0;

    const char* cands[4];
    char c1[MAX_PATH], c2[MAX_PATH];
    snprintf(c1, sizeof(c1), "%s\\cheat32.dll", self);
    snprintf(c2, sizeof(c2), "%s\\cheat32.dll", self);   /* ayni dizin */
    cands[0] = c1;
    cands[1] = "C:\\zula\\cheat32.dll";
    cands[2] = "C:\\zula\\build\\cheat32.dll";
    cands[3] = NULL;
    for (int i = 0; cands[i]; i++) {
        DWORD a = GetFileAttributesA(cands[i]);
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) {
            snprintf(dllPath, sizeof(dllPath), "%s", cands[i]);
            break;
        }
    }
    char b[256];
    if (!dllPath[0]) {
        snprintf(b, sizeof(b), "HATA cheat32.dll bulunamadi (kod=2)");
        printf("%s\n", b); if (quiet) quiet_log(b);
        return 2;
    }
    snprintf(b, sizeof(b), "dll=%s pid=%lu", dllPath, pid);
    if (quiet) quiet_log(b); else puts(b);

    HANDLE h = drv_open();
    if (h == INVALID_HANDLE_VALUE) {
        snprintf(b, sizeof(b), "HATA surucu acilamadi (kod=1)");
        printf("%s\n", b); if (quiet) quiet_log(b);
        return 1;
    }
    int rc = gate_inject(h, pid, dllPath, quiet, 0 /* sonsuz */);
    CloseHandle(h);
    return rc;
}

/* eject: ZF_REQ_EJECT yaz */
static int cmd_eject(bool quiet)
{
    req_write(ZF_REQ_EJECT);
    char b[64];
    snprintf(b, sizeof(b), "OK ZF_REQ_EJECT yazildi");
    printf("%s\n", b); if (quiet) quiet_log(b);
    return 0;
}

/* status: shared_ctl oku */
static int cmd_status(bool quiet)
{
    char b[320];
    HANDLE m = OpenFileMappingW(FILE_MAP_READ, FALSE, ZCTL_NAME);
    if (!m) {
        snprintf(b, sizeof(b), "YOK halka yok (kod=2)");
        printf("%s\n", b); if (quiet) quiet_log(b);
        return 2;
    }
    Zctl* z = (Zctl*)MapViewOfFile(m, FILE_MAP_READ, 0, 0, sizeof(Zctl));
    if (!z) { CloseHandle(m); return 1; }
    if (z->magic != ZCTL_MAGIC || z->ver != ZCTL_VER) {
        snprintf(b, sizeof(b), "HATA sozlesme uyumsuz magic=0x%08X ver=%u",
                 z->magic, z->ver);
        UnmapViewOfFile(z); CloseHandle(m);
        printf("%s\n", b); if (quiet) quiet_log(b);
        return 1;
    }
    snprintf(b, sizeof(b),
             "OK pid=%u base=0x%llX anchor=0x%llX fields=%u ent=%u flags=0x%X d3d=%d frames=%lu status=%s",
             z->pid,
             (unsigned long long)z->acknexBase,
             (unsigned long long)z->viewAnchor,
             z->resolvedFields, z->entityCount, z->flags,
             (z->flags & ZF_D3D_HOOKED) ? 1 : 0,
             (unsigned long)z->frameCount,
             z->status);
    UnmapViewOfFile(z); CloseHandle(m);
    printf("%s\n", b); if (quiet) quiet_log(b);
    return 0;
}

/* kdmapper yolunu bul: script ile ayni sirada ara */
static bool kdmapper_path(char* out, size_t outSz)
{
    char self[MAX_PATH] = { 0 };
    GetModuleFileNameA(NULL, self, MAX_PATH);
    char* sl = strrchr(self, '\\');
    if (sl) *sl = 0;

    char c1[MAX_PATH], c2[MAX_PATH], c3[MAX_PATH];
    snprintf(c1, sizeof(c1), "%s\\..\\deps\\kdmapper\\kdmapper\\kdmapper.exe", self);
    snprintf(c2, sizeof(c2), "C:\\Users\\Baran\\Desktop\\zula\\deps\\kdmapper\\kdmapper\\kdmapper.exe");
    snprintf(c3, sizeof(c3), "%s\\kdmapper.exe", self);
    const char* cands[] = { c1, c2, c3, NULL };
    for (int i = 0; cands[i]; i++) {
        DWORD a = GetFileAttributesA(cands[i]);
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) {
            snprintf(out, outSz, "%s", cands[i]);
            return true;
        }
    }
    return false;
}

/* surucuyu kdmapper ile yukle, bitmesini bekle */
static int drv_load_kdmapper(bool quiet)
{
    char b[512];

    /* zaten yuklu mu? */
    HANDLE h = drv_open();
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        snprintf(b, sizeof(b), "OK surucu zaten yuklu");
        if (quiet) quiet_log(b); else puts(b);
        return 0;
    }

    /* surucu dosyasini bul */
    char sysPath[MAX_PATH] = { 0 };
    char self[MAX_PATH] = { 0 };
    GetModuleFileNameA(NULL, self, MAX_PATH);
    char* sl = strrchr(self, '\\');
    if (sl) *sl = 0;
    char sc1[MAX_PATH], sc2[MAX_PATH];
    snprintf(sc1, sizeof(sc1), "%s\\zuladrv.sys", self);
    snprintf(sc2, sizeof(sc2), "%s\\..\\build\\zuladrv.sys", self);
    const char* scands[] = { "C:\\zula\\zuladrv.sys", sc1, sc2,
                              "C:\\Users\\Baran\\Desktop\\zula\\build\\zuladrv.sys", NULL };
    for (int i = 0; scands[i]; i++) {
        DWORD a = GetFileAttributesA(scands[i]);
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY))
            { snprintf(sysPath, sizeof(sysPath), "%s", scands[i]); break; }
    }
    if (!sysPath[0]) {
        snprintf(b, sizeof(b), "HATA zuladrv.sys bulunamadi (kod=2)");
        if (quiet) quiet_log(b); else puts(b);
        return 2;
    }

    /* kdmapper'i bul */
    char kdm[MAX_PATH] = { 0 };
    if (!kdmapper_path(kdm, sizeof(kdm))) {
        snprintf(b, sizeof(b), "HATA kdmapper.exe bulunamadi (kod=2)");
        if (quiet) quiet_log(b); else puts(b);
        return 2;
    }

    snprintf(b, sizeof(b), "kdmapper: %s  sys: %s", kdm, sysPath);
    if (quiet) quiet_log(b); else puts(b);

    /* komut satirini olustur ve calistir */
    char cmd[MAX_PATH * 2 + 8];
    snprintf(cmd, sizeof(cmd), "\"%s\" \"%s\"", kdm, sysPath);

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si)); si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));

    /* kdmapper kendi konsolunu acmasin; stdout/stderr'i devral */
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE,
                        CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        snprintf(b, sizeof(b), "HATA kdmapper baslatilamadi (GLE=%lu kod=1)",
                 GetLastError());
        if (quiet) quiet_log(b); else puts(b);
        return 1;
    }

    /* en fazla 15 saniye bekle */
    DWORD wait = WaitForSingleObject(pi.hProcess, 15000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    if (wait != WAIT_OBJECT_0) {
        snprintf(b, sizeof(b), "HATA kdmapper zaman asimina ugradi (kod=1)");
        if (quiet) quiet_log(b); else puts(b);
        return 1;
    }

    snprintf(b, sizeof(b), "kdmapper exit=%lu", exitCode);
    if (quiet) quiet_log(b); else puts(b);

    /* cihaz gonunde gorunur olmasi icin kisa bekleme */
    Sleep(1000);

    h = drv_open();
    if (h == INVALID_HANDLE_VALUE) {
        snprintf(b, sizeof(b), "HATA kdmapper sonrasi surucu acilamadi (kod=1)");
        if (quiet) quiet_log(b); else puts(b);
        return 1;
    }
    CloseHandle(h);
    snprintf(b, sizeof(b), "OK surucu yuklu (kdmapper)");
    if (quiet) quiet_log(b); else puts(b);
    return 0;
}

static int cmd_drv(bool load, bool quiet)
{
    char b[256];
    if (load) {
        return drv_load_kdmapper(quiet);
    }
    HANDLE h = drv_open();
    if (h != INVALID_HANDLE_VALUE) {
        DWORD ret = 0;
        DeviceIoControl(h, IOCTL_ZULA_UNLOAD, NULL, 0, NULL, 0, &ret, NULL);
        CloseHandle(h);
    }
    snprintf(b, sizeof(b), "OK surucu indirme istendi (UNLOAD IOCTL)");
    if (quiet) quiet_log(b); else puts(b);
    return 0;
}

/* ================= help / REPL ================= */
static void help()
{
    puts("komutlar: drv load|unload, pid, scan, inject, eject, status, quit");
    puts("inject: pd3ddev kapisi -> cheat32.dll MANUAL_MAP (overlay.exe YOK)");
    puts("hata kodlari: 0=basarili 1=hata 2=durum yok");
}

static int run_cmd(char* line, bool* quit)
{
    *quit = false;
    char* s = line;
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n && (s[n-1] == '\n' || s[n-1] == '\r' || s[n-1] == ' ')) s[--n] = 0;
    if (!*s) { help(); return 0; }

    char cmd[32] = { 0 }, arg[64] = { 0 };
    sscanf(s, "%31s %63s", cmd, arg);

    if (_stricmp(cmd, "quit") == 0 || _stricmp(cmd, "q") == 0)
        { *quit = true; puts("OK cikis"); return 0; }
    if (_stricmp(cmd, "help") == 0 || _stricmp(cmd, "?") == 0)
        { help(); return 0; }
    if (_stricmp(cmd, "pid") == 0)    return cmd_pid(false);
    if (_stricmp(cmd, "scan") == 0)   return cmd_scan(false);
    if (_stricmp(cmd, "status") == 0) return cmd_status(false);
    if (_stricmp(cmd, "inject") == 0) {
        DWORD p = pid_find();
        if (!p) { puts("YOK oyun pid yok (kod=2)"); return 2; }
        return cmd_inject(p, false);
    }
    if (_stricmp(cmd, "eject") == 0 || _stricmp(cmd, "detach") == 0)
        return cmd_eject(false);
    if (_stricmp(cmd, "drv") == 0) {
        if (_stricmp(arg, "load") == 0)   return cmd_drv(true, false);
        if (_stricmp(arg, "unload") == 0) return cmd_drv(false, false);
        puts("HATA drv load|unload gerekli"); return 1;
    }
    printf("HATA bilinmeyen komut: %s\n", cmd);
    help(); return 1;
}

static int repl()
{
    puts("loader.exe REPL - inject artik pd3ddev kapisi (cheat32.dll mmap)");
    char line[256];
    int last = 0;
    for (;;) {
        fputs("zula> ", stdout); fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) break;
        bool q = false;
        last = run_cmd(line, &q);
        if (q) break;
    }
    return last;
}

/* ================= FAZ 0 arka plan komut thread'i ================= */
static volatile bool g_cmdQuit   = false;
static volatile bool g_cmdDetach = false;
static volatile bool g_cmdStatus = false;
static volatile bool g_cmdRun    = true;

static DWORD WINAPI cmd_thread(LPVOID)
{
    char line[256];
    while (g_cmdRun && fgets(line, sizeof(line), stdin)) {
        char c[32] = { 0 };
        if (sscanf(line, "%31s", c) != 1) continue;
        if (_stricmp(c, "quit") == 0 || _stricmp(c, "q") == 0)
            { g_cmdQuit = true; say("quit istendi"); }
        else if (_stricmp(c, "detach") == 0)
            { g_cmdDetach = true; say("detach istendi"); }
        else if (_stricmp(c, "status") == 0)
            { g_cmdStatus = true; say("status istendi"); }
        else
            say("HATA bilinmeyen komut: %s", c);
    }
    return 0;
}

static void service_cmds()
{
    if (g_cmdStatus) { g_cmdStatus = false; cmd_status(false); }
    if (g_cmdDetach) { g_cmdDetach = false; cmd_eject(false); }
}

static bool game_alive(DWORD pid)
{
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!h) return false;
    DWORD w = WaitForSingleObject(h, 0);
    CloseHandle(h);
    return w == WAIT_TIMEOUT;
}

/* ================= main ================= */
int main(int argc, char** argv)
{
    bool console = false;
    DWORD explicitPid = 0;

    SetConsoleTitleW(L"zula - sithra");

    for (int i = 1; i < argc; i++) {
        if (_stricmp(argv[i], "--console") == 0) console = true;
        else if (_stricmp(argv[i], "--pid") == 0 && i + 1 < argc)
            explicitPid = (DWORD)strtoul(argv[++i], NULL, 10);
    }

    /* --console: REPL veya tek komut */
    if (console) {
        /* kalan arglar komut olarak isle */
        char line[256] = { 0 };
        size_t off = 0;
        for (int i = 1; i < argc; i++) {
            if (_stricmp(argv[i], "--console") == 0) continue;
            size_t l = strlen(argv[i]);
            if (off + l + 2 >= sizeof(line)) break;
            memcpy(line + off, argv[i], l);
            off += l; line[off++] = ' ';
        }
        line[off] = 0;
        if (off > 0) {
            bool q = false;
            return run_cmd(line, &q);
        }
        return repl();
    }

    /* --pid N: belirli surece dogrudan enjekte et, kapan */
    if (explicitPid) {
        say("pid %lu (dogrudan)", explicitPid);
        HANDLE h = drv_open();
        if (h == INVALID_HANDLE_VALUE) { say("HATA surucu acilamadi"); return 1; }
        int rc = cmd_inject(explicitPid, true);
        CloseHandle(h);
        return rc;
    }

    /* VARSAYILAN: FAZ 0 durum makinesi */
    CreateThread(NULL, 0, cmd_thread, NULL, 0, NULL);
    bool drvWarn = false, gameWarn = false, injected = false;
    bool kdmTried = false;   /* bir oturumda bir kez kdmapper dene */

    for (;;) {
        if (g_cmdQuit) break;
        service_cmds();

        /* 1: surucu - acik degil ise kdmapper ile yukle (bir kez) */
        HANDLE drv = drv_open();
        if (drv == INVALID_HANDLE_VALUE) {
            if (!kdmTried) {
                say("driver not ready. kdmapper ile yukleniyor...");
                kdmTried = true;
                int r = drv_load_kdmapper(false);
                if (r != 0) say("kdmapper basarisiz (kod=%d) - elle yukleyin", r);
                Sleep(500); continue;
            }
            if (!drvWarn) { say("driver not ready."); drvWarn = true; }
            Sleep(500); continue;
        }
        drvWarn  = false;
        kdmTried = false;   /* surucu yuklu: bir sonraki kopuklukta tekrar dene */

        /* 2: oyun */
        DWORD pid = pid_find_any();
        if (!pid) {
            CloseHandle(drv);
            if (!gameWarn) { say("game waiting."); gameWarn = true; }
            Sleep(500); continue;
        }
        gameWarn = false;
        say("pid %lu", pid);

        /* 3+4: GET_MODULE + pd3ddev kapisi + mmap */
        if (!injected) {
            /* dll yolunu bul */
            char dllPath[MAX_PATH] = { 0 };
            char self[MAX_PATH] = { 0 };
            GetModuleFileNameA(NULL, self, MAX_PATH);
            char* sl = strrchr(self, '\\');
            if (sl) *sl = 0;
            char c1[MAX_PATH];
            snprintf(c1, sizeof(c1), "%s\\cheat32.dll", self);
            const char* cands[] = { c1, "C:\\zula\\cheat32.dll",
                                    "C:\\zula\\build\\cheat32.dll", NULL };
            for (int i = 0; cands[i]; i++) {
                DWORD a = GetFileAttributesA(cands[i]);
                if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY))
                    { snprintf(dllPath, sizeof(dllPath), "%s", cands[i]); break; }
            }
            if (!dllPath[0]) {
                say("HATA cheat32.dll bulunamadi");
                CloseHandle(drv); Sleep(2000); continue;
            }
            say("dll=%s", dllPath);

            int rc = gate_inject(drv, pid, dllPath, false, 0);
            if (rc != 0) {
                say("enjeksiyon basarisiz (kod=%d) - yeniden denenecek", rc);
                CloseHandle(drv); Sleep(2000); continue;
            }
            injected = true;
            say("attached. bas");
            {
                HWND cw = GetConsoleWindow();
                ShowWindow(cw, SW_MINIMIZE);
            }
        }
        CloseHandle(drv);

        /* 5: oyun kapaninca don */
        for (;;) {
            if (g_cmdQuit) { g_cmdRun = false; return 0; }
            service_cmds();
            if (!game_alive(pid)) break;
            Sleep(500);
        }
        say("game closed.");
        injected = false;
        gameWarn = false;
    }

    g_cmdRun = false;
    return 0;
}
