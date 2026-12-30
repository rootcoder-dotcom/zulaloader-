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

/* ================= SELFCHECK: S0-S4 (tek komut, tek rapor) =================
   Dis ortamdan surucu IOCTL ile okur/yazar; DLL sayaçlarini
   Local\zula_self mapping'inden alir. Surec oldurulmez. */
static HANDLE   sc_drv = INVALID_HANDLE_VALUE;
static DWORD    sc_pid = 0;
static uint64_t sc_ack = 0, sc_ackSize = 0;
static FILE*    sc_logf = NULL;

static void sc_log(const char* fmt, ...)
{
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    if (sc_logf) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(sc_logf, "[%02d:%02d:%02d] %s\n", t.wHour, t.wMinute, t.wSecond, b);
        fflush(sc_logf);
    }
}

static bool sc_read(uint64_t addr, void* buf, size_t n)
{
    size_t total = FIELD_OFFSET(ZULA_READ_MEMORY, Data) + n;
    ZULA_READ_MEMORY* rm = (ZULA_READ_MEMORY*)malloc(total);
    if (!rm) return false;
    memset(rm, 0, total);
    rm->Pid = sc_pid;
    rm->Address = addr;
    rm->Size = n;
    DWORD ret = 0;
    BOOL ok = DeviceIoControl(sc_drv, IOCTL_ZULA_READ_MEMORY,
                              rm, (DWORD)total, rm, (DWORD)total, &ret, NULL);
    bool good = (ok && ret >= FIELD_OFFSET(ZULA_READ_MEMORY, Data) + n);
    if (good) memcpy(buf, rm->Data, n);
    else memset(buf, 0, n);
    free(rm);
    return good;
}

static uint32_t sc_rd32(uint64_t a)
{
    uint32_t v = 0;
    sc_read(a, &v, 4);
    return v;
}

static bool sc_write(uint64_t addr, const void* buf, size_t n)
{
    size_t total = FIELD_OFFSET(ZULA_WRITE_MEMORY, Data) + n;
    ZULA_WRITE_MEMORY* wm = (ZULA_WRITE_MEMORY*)malloc(total);
    if (!wm) return false;
    memset(wm, 0, total);
    wm->Pid = sc_pid;
    wm->Address = addr;
    wm->Size = n;
    memcpy(wm->Data, buf, n);
    DWORD ret = 0;
    BOOL ok = DeviceIoControl(sc_drv, IOCTL_ZULA_WRITE_MEMORY,
                              wm, (DWORD)total, wm, (DWORD)total, &ret, NULL);
    free(wm);
    return ok != FALSE;
}

static bool sc_wr32(uint64_t a, uint32_t v)
{
    return sc_write(a, &v, 4);
}

static unsigned sc_crc32(const unsigned char* p, unsigned n)
{
    unsigned c = 0xFFFFFFFFu;
    for (unsigned i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

static bool sc_ini_get(const char* key, char* out, size_t cap)
{
    out[0] = 0;
    const char* paths[2] = { "C:\\zula\\cheat.ini", "C:\\zula\\offsets.ini" };
    size_t kl = strlen(key);
    for (int f = 0; f < 2; f++) {
        FILE* fp = fopen(paths[f], "r");
        if (!fp) continue;
        char line[256];
        while (fgets(line, sizeof(line), fp)) {
            if (strncmp(line, key, kl) == 0 && line[kl] == '=') {
                char* v = line + kl + 1;
                size_t l = strlen(v);
                while (l && (v[l-1] == '\n' || v[l-1] == '\r' || v[l-1] == ' ')) v[--l] = 0;
                snprintf(out, cap, "%s", v);
                fclose(fp);
                return true;
            }
        }
        fclose(fp);
    }
    return false;
}

static bool sc_ini_get_u32(const char* key, uint32_t* out)
{
    char v[64];
    if (!sc_ini_get(key, v, sizeof(v))) return false;
    *out = (uint32_t)strtoul(v, NULL, 16);
    return true;
}

struct ScSt { int ok; char why[200]; };   /* 1 PASS, 0 FAIL, -1 SKIP */
static ScSt S0, S1, S2, S3, S4a, S4b, S4c, S4d, S4e, S4f;

static uint32_t sc_entList[64];
static int      sc_entN = 0;
static uint32_t sc_playerList[64];
static int      sc_playerN = 0;

/* model adi oku (entity+0x260 -> model+0x10) */
static void sc_model_name(uint32_t p, char* out, size_t cap)
{
    out[0] = 0;
    uint32_t mp = p ? sc_rd32((uint64_t)p + 0x260) : 0;
    if (mp < 0x10000u) return;
    char buf[48];
    memset(buf, 0, sizeof(buf));
    sc_read((uint64_t)mp + 0x10, buf, sizeof(buf) - 1);
    size_t j = 0;
    for (; j + 1 < cap && buf[j]; j++) {
        unsigned char c = (unsigned char)buf[j];
        if (c < 32 || c > 126) break;
        out[j] = (char)c;
    }
    out[j] = 0;
}

static bool sc_is_player_name(const char* n)
{
    if (!n || !*n) return false;
    bool mesh = false, body = false;
    for (const char* s = n; *s; s++) {
        if (s[0] == 'M' && s[1] == 'E' && s[2] == 'S' && s[3] == 'H') mesh = true;
        if (s[0] == 'C' && s[1] == 'H' && s[2] == 'A' && s[3] == 'R') body = true;
        if (s[0] == 'F' && s[1] == 'P' && s[2] == 'S') body = true;
    }
    return mesh && body;
}

static bool sc_selfctl_read(SelfCtl* out)
{
    memset(out, 0, sizeof(*out));
    HANDLE m = OpenFileMappingW(FILE_MAP_READ, FALSE, SELFCTL_NAME);
    if (!m) return false;
    SelfCtl* s = (SelfCtl*)MapViewOfFile(m, FILE_MAP_READ, 0, 0, sizeof(SelfCtl));
    if (!s) { CloseHandle(m); return false; }
    if (s->magic != SELFCTL_MAGIC || s->ver != SELFCTL_VER) { UnmapViewOfFile(s); CloseHandle(m); return false; }
    memcpy(out, s, sizeof(SelfCtl));
    UnmapViewOfFile(s);
    CloseHandle(m);
    return true;
}

static void sc_S0(void)
{
    DWORD pid = pid_find_any();
    if (!pid) { S0.ok = 0; snprintf(S0.why, sizeof(S0.why), "zula.exe calismiyor"); return; }
    sc_pid = pid;

    bool allOk = true;
    char why[200] = { 0 };
    ULONGLONG up = 0;
    {
        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (hp) {
            FILETIME cr, ex, k, u;
            if (GetProcessTimes(hp, &cr, &ex, &k, &u)) {
                ULONGLONG c = ((ULONGLONG)cr.dwHighDateTime << 32) | cr.dwLowDateTime;
                FILETIME now;
                GetSystemTimeAsFileTime(&now);
                ULONGLONG n = ((ULONGLONG)now.dwHighDateTime << 32) | now.dwLowDateTime;
                up = (n - c) / 10000000ULL;
            }
            CloseHandle(hp);
        }
        sc_log("[S0] zula.exe pid=%lu acik=%llus", pid, up);
    }

    sc_drv = drv_open();
    if (sc_drv == INVALID_HANDLE_VALUE) {
        S0.ok = 0; snprintf(S0.why, sizeof(S0.why), "surucu cihazi acilamadi");
        sc_log("[S0] FAIL surucu yok"); return;
    }
    sc_log("[S0] surucu cihazi OK");

    ZULA_GET_MODULE gm;
    memset(&gm, 0, sizeof(gm));
    gm.Pid = pid;
    wcsncpy_s(gm.ModuleName, L"acknex.dll", _TRUNCATE);
    DWORD ret = 0;
    if (!DeviceIoControl(sc_drv, IOCTL_ZULA_GET_MODULE, &gm, sizeof(gm),
                         &gm, sizeof(gm), &ret, NULL) || !gm.Base) {
        S0.ok = 0; snprintf(S0.why, sizeof(S0.why), "acknex.dll PEB32'de yok");
        sc_log("[S0] FAIL acknex.dll yok"); return;
    }
    sc_ack = gm.Base;
    sc_ackSize = gm.Size;
    sc_log("[S0] acknex.dll base=0x%llX size=0x%llX", (unsigned long long)sc_ack,
           (unsigned long long)sc_ackSize);

    /* acknexVer: disk dosyasi (boyut + ilk 8 bayt CRC) vs offsets.ini */
    {
        char key[64] = { 0 };
        FILE* f = fopen("C:\\zula\\Game\\acknex.dll", "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            long sz = ftell(f);
            rewind(f);
            unsigned char b8[8] = { 0 };
            size_t rd = fread(b8, 1, 8, f);
            fclose(f);
            if (sz > 0 && rd == 8)
                snprintf(key, sizeof(key), "%08lX_%08X", (unsigned long)sz, sc_crc32(b8, 8));
        }
        char want[64] = { 0 };
        sc_ini_get("acknexVer", want, sizeof(want));
        bool verMatch = (want[0] && strcmp(want, key) == 0);
        sc_log("[S0] acknexVer disk=%s offsets.ini=%s eslesme=%d", key, want, verMatch ? 1 : 0);
        if (!verMatch) { allOk = false; snprintf(why, sizeof(why), "acknexVer uyusmuyor (disk=%s ini=%s)", key, want); }
    }

    /* cheat.ini kombinasyonu */
    uint32_t whMode = 0, teamMode = 0, aim = 0, esp = 0;
    sc_ini_get_u32("whMode", &whMode);
    sc_ini_get_u32("teamMode", &teamMode);
    sc_ini_get_u32("aim", &aim);
    sc_ini_get_u32("esp", &esp);
    sc_log("[S0] cheat.ini whMode=%u teamMode=%u aim=%u esp=%u", whMode, teamMode, aim, esp);

    /* hook sagligi + ESP/aimbot thread tick'i (Local\zula_self) */
    {
        SelfCtl a, b;
        if (!sc_selfctl_read(&a)) {
            allOk = false;
            snprintf(why, sizeof(why), "DLL enjekte degil / Local\\zula_self yok");
            sc_log("[S0] FAIL selfctl mapping yok");
        } else {
            Sleep(1200);
            if (!sc_selfctl_read(&b)) {
                allOk = false;
                snprintf(why, sizeof(why), "selfctl okuma 2 basarisiz");
            } else {
                uint32_t df = b.frameCount - a.frameCount;
                uint32_t dt = b.espTick - a.espTick;
                sc_log("[S0] present frames=%u espTick=%u (1.2sn) -> ~%.0f fps",
                       df, dt, (double)df / 1.2);
                /* hook canli: 1.2 sn'de >=30 kare (25+ fps yeterli) */
                if (df < 30) {
                    allOk = false;
                    snprintf(why, sizeof(why), "present sayaci artmadi (%u kare/1.2sn)", df);
                } else if (dt < 30) {
                    allOk = false;
                    snprintf(why, sizeof(why), "esp/aimbot thread tick'i artmadi (%u kare/1.2sn)", dt);
                }
            }
        }
    }

    S0.ok = allOk ? 1 : 0;
    snprintf(S0.why, sizeof(S0.why), "%s", allOk ? "ortam saglikli" : why);
    sc_log("[S0] %s", allOk ? "PASS" : "FAIL");
}

static void sc_S1(void)
{
    sc_log("[S1] entNextRva=0xAE230 ENGINE_VARS=0x%llX",
           (unsigned long long)(sc_ack + 0x251770));
    uint32_t head = sc_rd32(sc_ack + 0x273E80);
    sc_log("[S1] head=0x%08X", head);
    if (!head || head < 0x10000) {
        S1.ok = 0;
        snprintf(S1.why, sizeof(S1.why), "head gecersiz=0x%08X", head);
        return;
    }
    uint32_t hmin = sc_rd32(sc_ack + 0x273E84);
    uint32_t hmax = sc_rd32(sc_ack + 0x273E88);
    uint32_t cur = head;
    int steps = 0, plaus = 0, cls45 = 0, modelOk = 0, loops = 0;
    uint32_t seen[64];
    int seenN = 0;
    char firstBad[120] = { 0 };
    sc_entN = 0;

    for (int i = 0; i < 64; i++) {
        if (!cur || cur < 0x10000 || (cur & 3u)) {
            snprintf(firstBad, sizeof(firstBad), "ilk gecersiz ptr=0x%08X adim=%d", cur, i);
            break;
        }
        for (int k = 0; k < seenN; k++) {
            if (seen[k] == cur) { loops = 1; snprintf(firstBad, sizeof(firstBad), "dongu ptr=0x%08X adim=%d", cur, i); break; }
        }
        if (loops) break;
        if (seenN < 64) seen[seenN++] = cur;
        steps++;
        uint32_t hdr = sc_rd32((uint64_t)cur);
        uint8_t cls = (uint8_t)(hdr >> 24);
        uint32_t model = sc_rd32((uint64_t)cur + 0x260);
        bool inArena = (hmin && hmax && hmin < hmax) ? (cur >= hmin && cur < hmax) : true;
        if (inArena) plaus++;
        if (cls == 4 || cls == 5) cls45++;
        if (model >= 0x10000u) modelOk++;
        if (i < 6)
            sc_log("[S1] %02d ptr=0x%08X cls=0x%02X model=0x%08X", i, cur, cls, model);
        if ((cls == 4 || cls == 5) && model >= 0x10000u && sc_entN < 64)
            sc_entList[sc_entN++] = cur;
        uint32_t nxt = sc_rd32((uint64_t)cur + 4u);
        if (!nxt || nxt == cur) break;
        cur = nxt;
    }
    sc_log("[S1] adim=%d plausible=%d cls45=%d modelOk=%d dongu=%d SEH=0 (surucu okuma)",
           steps, plaus, cls45, modelOk, loops);
    bool ok = (sc_entN >= 5) && loops == 0;
    S1.ok = ok ? 1 : 0;
    snprintf(S1.why, sizeof(S1.why), "%s",
             ok ? ">=5 gecerli entity, dongu yok" : (firstBad[0] ? firstBad : "<5 gecerli entity"));

    /* derin yuruyus: sadece OYUNCU entity'leri (CHAR ve FPS on ekli MESH modelleri) topla -
       bayrak testleri (S4d/e/f) oyunculara yapilmali, silahlara degil */
    sc_playerN = 0;
    {
        uint32_t c = head;
        for (int i = 0; i < 1024 && c && c >= 0x10000u && !(c & 3u); i++) {
            uint32_t hdr = sc_rd32((uint64_t)c);
            uint8_t cls = (uint8_t)(hdr >> 24);
            if (cls == 4 || cls == 5) {
                char nm[40];
                sc_model_name(c, nm, sizeof(nm));
                if (sc_is_player_name(nm) && sc_playerN < 64) {
                    sc_playerList[sc_playerN++] = c;
                    if (sc_playerN <= 8)
                        sc_log("[S1p] oyuncu[%d] ptr=0x%08X model=%s", sc_playerN - 1, c, nm);
                }
            }
            uint32_t nxt = sc_rd32((uint64_t)c + 4u);
            if (!nxt || nxt == c) break;
            c = nxt;
        }
        sc_log("[S1p] derin yuruyus: %d oyuncu entity", sc_playerN);
    }
}

static void sc_S2(void)
{
    uint32_t me = sc_rd32(sc_ack + 0x252098);
    uint32_t player = sc_rd32(sc_ack + 0x252124);
    uint32_t local = 0;
    SelfCtl s;
    if (sc_selfctl_read(&s)) local = s.localPtr;

    /* derin liste uyeligi: oyuncular ekipmanlardan sonra gelir, 64 adim yetmez */
    auto inListDeep = [&](uint32_t ptr) -> bool {
        if (ptr < 0x10000u) return false;
        uint32_t cur = sc_rd32(sc_ack + 0x273E80);
        for (int i = 0; i < 1024 && cur && cur >= 0x10000u && !(cur & 3u); i++) {
            if (cur == ptr) return true;
            uint32_t nxt = sc_rd32((uint64_t)cur + 4u);
            if (!nxt || nxt == cur) break;
            cur = nxt;
        }
        return false;
    };

    struct { const char* nm; uint32_t p; } cands[3] = {
        { "proc_local(selfctl)", local }, { "me", me }, { "player", player }
    };
    int pass = 0;
    for (int i = 0; i < 3; i++) {
        uint32_t p = cands[i].p;
        uint8_t cls = p ? (uint8_t)(sc_rd32((uint64_t)p) >> 24) : 0;
        bool inList = inListDeep(p);
        bool ok = (p >= 0x10000u && (cls == 4 || cls == 5) && inList);
        if (ok) pass++;
        /* model adini da oku (p+0x260 -> model+0x10) */
        char mname[40] = "?";
        uint32_t mp = p ? sc_rd32((uint64_t)p + 0x260) : 0;
        if (mp >= 0x10000u) {
            char buf[40];
            memset(buf, 0, sizeof(buf));
            sc_read((uint64_t)mp + 0x10, buf, sizeof(buf) - 1);
            size_t j = 0;
            for (; j + 1 < sizeof(mname) && buf[j]; j++) {
                unsigned char c = (unsigned char)buf[j];
                if (c < 32 || c > 126) break;
                mname[j] = (char)c;
            }
            mname[j] = 0;
        }
        sc_log("[S2] %s=0x%08X cls=0x%02X listede=%d model=%s -> %s",
               cands[i].nm, p, cls, inList ? 1 : 0, mname, ok ? "OK" : "HAYIR");
    }
    S2.ok = (pass >= 1) ? 1 : 0;
    snprintf(S2.why, sizeof(S2.why), "%s", pass >= 1 ? "yerel oyuncu bulundu" : "uc yol da gecersiz/listedek yok");
}

static void sc_S3(void)
{
    uint32_t hpOff = 0, teamOff = 0;
    sc_ini_get_u32("hpOff", &hpOff);
    sc_ini_get_u32("teamOff", &teamOff);
    sc_log("[S3] hpOff=0x%X teamOff=0x%X", hpOff, teamOff);

    if (!hpOff && !teamOff) {
        S3.ok = 0;
        snprintf(S3.why, sizeof(S3.why), "teamOff/hpOff gecersiz (0/0)");
        sc_log("[S3] FAIL teamOff/hpOff gecersiz");
        return;
    }
    /* self hp + first-5 team diffs */
    uint32_t selfP = 0;
    SelfCtl s;
    if (sc_selfctl_read(&s)) selfP = s.localPtr;
    bool hpOk = false, teamDiff = false;
    if (hpOff && selfP) {
        uint32_t hp = sc_rd32((uint64_t)selfP + hpOff);
        hpOk = (hp >= 1 && hp <= 100);
        sc_log("[S3] kendi hp=%u (1..100:%d)", hp, hpOk ? 1 : 0);
    }
    if (teamOff && selfP) {
        uint32_t myTeam = sc_rd32((uint64_t)selfP + teamOff);
        int n = 0;
        for (int i = 0; i < sc_playerN && n < 5; i++) {
            if (sc_playerList[i] == selfP) continue;
            uint32_t tv = sc_rd32((uint64_t)sc_playerList[i] + teamOff);
            sc_log("[S3] oyuncu[%d] team=%u (kendi=%u)", n, tv, myTeam);
            if (tv != myTeam) teamDiff = true;
            n++;
        }
    }
    bool ok = (hpOk || !hpOff) && (teamDiff || !teamOff) && (hpOff || teamOff);
    S3.ok = ok ? 1 : 0;
    snprintf(S3.why, sizeof(S3.why), "%s", ok ? "hp/team gecerli" : "hp/team aralik disi");
}

static void sc_S4a(void)
{
    SelfCtl a, b;
    if (!sc_selfctl_read(&a)) { S4a.ok = -1; snprintf(S4a.why, sizeof(S4a.why), "selfctl yok"); return; }
    Sleep(1500);
    if (!sc_selfctl_read(&b)) { S4a.ok = -1; snprintf(S4a.why, sizeof(S4a.why), "selfctl yok"); return; }
    uint32_t frames = b.espTick - a.espTick;
    uint32_t boxFrames = b.boxFrames - a.boxFrames;
    uint32_t boxes = b.boxCountSum - a.boxCountSum;
    float hsum = b.boxHSum - a.boxHSum;
    float avgH = boxes ? (hsum / (float)boxes) : 0.f;
    uint32_t boxless = b.entLast > b.drawnLast ? (b.entLast - b.drawnLast) : 0;
    sc_log("[S4a] frames=%u kutuCizilenKare=%u toplamKutu=%u ortKutuBoyu=%.1fpx kutusuz=%u",
           frames, boxFrames, boxes, avgH, boxless);
    bool ok = (boxes >= 1) && (boxFrames >= 50) && (frames >= 60);
    S4a.ok = ok ? 1 : 0;
    snprintf(S4a.why, sizeof(S4a.why), "%s", ok ? "kutu ciziliyor" : "kutu yok (siluet/projeksiyon kopuk)");
}

static void sc_S4b(void)
{
    uint32_t aim = 0, aimKey = 0;
    sc_ini_get_u32("aim", &aim);
    sc_ini_get_u32("aimKey", &aimKey);
    if (!aim) {
        S4b.ok = 0;
        snprintf(S4b.why, sizeof(S4b.why), "aim kapali (cheat.ini aim=0)");
        sc_log("[S4b] FAIL aim kapali");
        return;
    }
    if (aimKey == 0 || aimKey > 0xFE) aimKey = 'G';
    /* aimbot yalnizca aim tusu basiliyken tarar -> tusu sentezle */
    keybd_event((BYTE)aimKey, 0, 0, 0);
    sc_log("[S4b] aim tusu 0x%X basili tutuluyor (0.6sn olcum)", aimKey);
    SelfCtl a, b;
    if (!sc_selfctl_read(&a)) { keybd_event((BYTE)aimKey, 0, KEYEVENTF_KEYUP, 0); S4b.ok = -1; snprintf(S4b.why, sizeof(S4b.why), "selfctl yok"); return; }
    Sleep(600);
    if (!sc_selfctl_read(&b)) { keybd_event((BYTE)aimKey, 0, KEYEVENTF_KEYUP, 0); S4b.ok = -1; snprintf(S4b.why, sizeof(S4b.why), "selfctl yok"); return; }
    keybd_event((BYTE)aimKey, 0, KEYEVENTF_KEYUP, 0);
    uint32_t fov = b.aimFovFrames - a.aimFovFrames;
    uint32_t okF = b.aimOkFrames - a.aimOkFrames;
    uint32_t cand = b.aimCandLast;
    sc_log("[S4b] fovAdayKare=%u hedefSeciliKare=%u sonFovAday=%u", fov, okF, cand);
    bool ok = (fov > 0) && (okF > 0);
    S4b.ok = ok ? 1 : 0;
    snprintf(S4b.why, sizeof(S4b.why), "%s", ok ? "FOV'da aday varken hedef seciliyor" : "hedef secilmiyor");
}

static void sc_S4c(void)
{
    uint32_t view = sc_rd32(sc_ack + 0x27FFB8);
    if (view < 0x10000u) view = sc_rd32(sc_ack + 0x252090);
    if (view < 0x10000u) view = sc_rd32(sc_ack + 0x252088);
    if (view < 0x10000u) {
        S4c.ok = 0;
        snprintf(S4c.why, sizeof(S4c.why), "view ptr bulunamadi");
        return;
    }
    uint32_t pan0 = sc_rd32((uint64_t)view + 0x34);
    uint32_t mvPtr = sc_rd32(sc_ack + 0x252174);
    unsigned char M0[64];
    memset(M0, 0, sizeof(M0));
    sc_read((uint64_t)mvPtr, M0, sizeof(M0));
    sc_log("[S4c] view=0x%08X pan0=0x%08X matViewPtr=0x%08X", view, pan0, mvPtr);

    static const char* uname[3] = { "aci*1024 derece", "aci*D2R*1024 radyan", "ham aci" };
    double d[3] = { 1.0 * 1024.0, (3.14159265358979323846 / 180.0) * 1024.0, 1.0 };
    for (int u = 0; u < 3; u++) {
        int32_t delta = (int32_t)(d[u] + 0.5);
        sc_wr32((uint64_t)view + 0x34, (uint32_t)((int32_t)pan0 + delta));
        Sleep(60);
        uint32_t rb = sc_rd32((uint64_t)view + 0x34);
        unsigned char M1[64];
        memset(M1, 0, sizeof(M1));
        sc_read((uint64_t)mvPtr, M1, sizeof(M1));
        bool matCh = (memcmp(M0, M1, sizeof(M0)) != 0);
        sc_log("[S4c] birim %d (%s): yaz=0x%08X geri=0x%08X matrisDegisti=%d",
               u, uname[u], (uint32_t)((int32_t)pan0 + delta), rb, matCh ? 1 : 0);
        sc_wr32((uint64_t)view + 0x34, pan0);   /* geri al */
        if (matCh) {
            S4c.ok = 1;
            snprintf(S4c.why, sizeof(S4c.why), "TUTTU: %s", uname[u]);
            return;
        }
    }
    S4c.ok = 0;
    snprintf(S4c.why, sizeof(S4c.why), "hicbir birim kamerayi dondurmedi");
}

static void sc_S4d(void)
{
    if (sc_playerN == 0) { S4d.ok = -1; snprintf(S4d.why, sizeof(S4d.why), "oyuncu entity yok"); return; }
    uint64_t e = sc_playerList[0];
    uint32_t orig = sc_rd32(e + 0x34);
    sc_wr32(e + 0x34, orig | 0x4000);
    uint32_t r0 = sc_rd32(e + 0x34);
    Sleep(110);
    uint32_t r1 = sc_rd32(e + 0x34);
    Sleep(600);
    uint32_t r60 = sc_rd32(e + 0x34);
    sc_log("[S4d] oyuncu ptr=0x%08X orig=0x%08X yaz=0x%08X aninda=0x%08X kare10=0x%08X kare60=0x%08X",
           (unsigned)(uint32_t)e, orig, orig | 0x4000, r0, r1, r60);
    if (r60 & 0x4000u) {
        sc_wr32(e + 0x34, orig);
        S4d.ok = 1;
        snprintf(S4d.why, sizeof(S4d.why), "bit 60 kare kalici");
        return;
    }
    /* engine resets: her-kare yazim dene */
    uint32_t last = r60;
    for (int i = 0; i < 12; i++) {
        last = sc_rd32(e + 0x34);
        sc_wr32(e + 0x34, last | 0x4000);
        Sleep(60);
    }
    last = sc_rd32(e + 0x34);
    bool held = (last & 0x4000u) != 0;
    sc_log("[S4d] engine resets -> her-kare yazim; son=0x%08X tuttu=%d", last, held ? 1 : 0);
    sc_wr32(e + 0x34, orig);
    S4d.ok = held ? 1 : 0;
    snprintf(S4d.why, sizeof(S4d.why), "%s", held ? "her-kare yazim tutuyor (whForce)" : "bit tutmuyor");
}

static int sc_oracle_read(void)
{
    HANDLE h = CreateFileA("C:\\zula\\proof_reply.txt", GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    char b[16];
    memset(b, 0, sizeof(b));
    DWORD rd = 0;
    bool ok = ReadFile(h, b, sizeof(b) - 1, &rd, NULL) != 0;
    CloseHandle(h);
    if (!ok || rd <= 0) return 0;
    if (b[0] == '1') return 1;
    if (b[0] == '0') return 2;
    return 0;
}

static void sc_oracle_prompt(const char* stage, unsigned idx, uint32_t ptr)
{
    char b[192];
    snprintf(b, sizeof(b), "stage=%s idx=%u ptr=0x%08X\r\n", stage, idx, ptr);
    HANDLE h = CreateFileA("C:\\zula\\proof_prompt.txt", GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    WriteFile(h, b, (DWORD)strlen(b), &wr, NULL);
    CloseHandle(h);
}

static void sc_S4e(void)
{
    if (sc_playerN == 0) { S4e.ok = -1; snprintf(S4e.why, sizeof(S4e.why), "oyuncu entity yok"); return; }
    uint32_t teamOff = 0;
    sc_ini_get_u32("teamOff", &teamOff);
    /* yerel oyuncunun takimi -> dusmanlari sec */
    uint32_t myTeam = 0;
    bool haveTeam = false;
    if (teamOff) {
        SelfCtl s;
        if (sc_selfctl_read(&s) && s.localPtr >= 0x10000u) {
            myTeam = sc_rd32((uint64_t)s.localPtr + teamOff);
            haveTeam = true;
            sc_log("[S4e] yerel takim degeri=%u (teamOff=0x%X)", myTeam, teamOff);
        }
    }
    uint32_t targets[5] = { 0 };
    uint32_t origs[5] = { 0 };
    int n = 0;
    for (int i = 0; i < sc_playerN && n < 5; i++) {
        uint32_t p = sc_playerList[i];
        bool isEnemy = true;
        if (haveTeam) {
            uint32_t tv = sc_rd32((uint64_t)p + teamOff);
            isEnemy = (tv != myTeam);
            if (i < 8) sc_log("[S4e] oyuncu[%d] ptr=0x%08X team=%u %s", i, p, tv, isEnemy ? "DUSMAN" : "takim");
        }
        if (!isEnemy) continue;
        targets[n] = p;
        origs[n] = sc_rd32((uint64_t)p + 0x34);
        sc_wr32((uint64_t)p + 0x34, origs[n] | 0x4000);
        n++;
    }
    if (n == 0) {
        S4e.ok = -1;
        snprintf(S4e.why, sizeof(S4e.why), "dusman bulunamadi (takim cozuldu ama farkli deger yok)");
        sc_log("[S4e] dusman yok");
        return;
    }
    sc_oracle_prompt("S4e", (unsigned)n, targets[0]);
    sc_log("[S4e] %d DUSMAN botuna 0x4000 yazildi; proof_reply.txt: 1=gorunur 0=gorunmez bekleniyor", n);
    int rep = 0;
    for (int t = 0; t < 20 && rep == 0; t++) {
        Sleep(300);
        rep = sc_oracle_read();
    }
    for (int i = 0; i < n; i++)
        sc_wr32((uint64_t)targets[i] + 0x34, origs[i]);
    if (rep == 1) {
        S4e.ok = 1;
        snprintf(S4e.why, sizeof(S4e.why), "5/5 bot gorunur (onay alindi)");
    } else {
        S4e.ok = 0;
        snprintf(S4e.why, sizeof(S4e.why), "gorsel onay alinamadi (0/yok)");
    }
    sc_log("[S4e] sonuc=%d", rep);
}

static void sc_S4f(void)
{
    if (sc_playerN == 0) { S4f.ok = -1; snprintf(S4f.why, sizeof(S4f.why), "oyuncu entity yok"); return; }
    uint64_t e = sc_playerList[0];
    for (uint32_t bit = 1u; bit; bit <<= 1) {
        uint32_t orig = sc_rd32(e + 0x34);
        sc_wr32(e + 0x34, orig | bit);
        sc_oracle_prompt("S4f", bit, (uint32_t)e);
        Sleep(200);
        int rep = sc_oracle_read();
        sc_wr32(e + 0x34, orig);
        if (rep == 1) {
            S4f.ok = 1;
            snprintf(S4f.why, sizeof(S4f.why), "gorunen bit=0x%08X (0x4000 varsayimi yanlis)", bit);
            sc_log("[S4f] gorunen bit=0x%08X", bit);
            return;
        }
    }
    S4f.ok = 0;
    snprintf(S4f.why, sizeof(S4f.why), "0x0001..0x80000000 hicbiri gorunmedi");
}

static const char* sc_okName(int ok)
{
    return ok == 1 ? "PASS" : (ok == 0 ? "FAIL" : "SKIP");
}

static const char* sc_fixFor(const char* stage)
{
    if (!strcmp(stage, "S0")) return "surucu/oyun/DLL enjeksiyonu ve acknexVer dogrulanacak";
    if (!strcmp(stage, "S1")) return "entNextRva (0xAE230) ve ENGINE_VARS/0x273E80 yeniden dogrulanacak";
    if (!strcmp(stage, "S2")) return "proc_local/me/player cozumu duzeltilecek";
    if (!strcmp(stage, "S3")) return "hpOff/teamOff yeniden bulunacak (filtre kapali kalir)";
    if (!strcmp(stage, "S4a")) return "siluet/projeksiyon duzeltilecek";
    if (!strcmp(stage, "S4b")) return "aimbot hedef secimi duzeltilecek";
    if (!strcmp(stage, "S4c")) return "kamera birimi sabitlenecek";
    if (!strcmp(stage, "S4d")) return "bayrak yazim dayanikliligi duzeltilecek";
    if (!strcmp(stage, "S4e")) return "bayrak gorselligi dogrulanacak (5 bot)";
    if (!strcmp(stage, "S4f")) return "dogru bayrak biti bulunacak";
    return "?";
}

static int cmd_selfcheck(void)
{
    DeleteFileA("C:\\zula\\proof_reply.txt");
    sc_logf = fopen("C:\\zula\\selfcheck.log", "w");
    sc_log("selfcheck basladi");
    S0.ok = S1.ok = S2.ok = S3.ok = S4a.ok = S4b.ok = S4c.ok = S4d.ok = S4e.ok = S4f.ok = -1;

    sc_S0();
    if (S0.ok == 1) sc_S1();
    if (S0.ok == 1 && S1.ok == 1) sc_S2();
    if (S0.ok == 1 && S1.ok == 1 && S2.ok == 1) sc_S3();

    /* S4: S3 fail ise sadece whForce (4d/4e/4f) + aimbot unit (4c) */
    bool s3ok = (S3.ok == 1);
    if (S0.ok == 1 && S1.ok == 1 && S2.ok == 1) {
        if (s3ok) {
            sc_S4a();
            sc_S4b();
        } else {
            S4a.ok = -1; snprintf(S4a.why, sizeof(S4a.why), "SKIP: S3 teamOff/hpOff gecersiz");
            S4b.ok = -1; snprintf(S4b.why, sizeof(S4b.why), "SKIP: S3 teamOff/hpOff gecersiz");
            sc_log("[S4a] SKIP (S3 fail)");
            sc_log("[S4b] SKIP (S3 fail)");
        }
        sc_S4c();
        sc_S4d();
        if (S4d.ok == 1) {
            sc_S4e();
            if (S4e.ok == 0) sc_S4f();
            else { S4f.ok = -1; snprintf(S4f.why, sizeof(S4f.why), "gerek yok (4e PASS)"); }
        } else {
            S4e.ok = -1; snprintf(S4e.why, sizeof(S4e.why), "SKIP: 4d FAIL");
            S4f.ok = -1; snprintf(S4f.why, sizeof(S4f.why), "SKIP: 4d FAIL");
        }
    }

    /* ilk kopuk halka */
    const char* first = "YOK";
    const char* fix = "yok";
    struct { ScSt* r; const char* nm; } all[] = {
        { &S0, "S0" }, { &S1, "S1" }, { &S2, "S2" }, { &S3, "S3" },
        { &S4a, "S4a" }, { &S4b, "S4b" }, { &S4c, "S4c" },
        { &S4d, "S4d" }, { &S4e, "S4e" }, { &S4f, "S4f" }
    };
    for (int i = 0; i < 10; i++) {
        if (all[i].r->ok == 0) { first = all[i].nm; fix = sc_fixFor(first); break; }
    }

    char block[1400];
    snprintf(block, sizeof(block),
             "===== SELFCHECK RAPOR =====\n"
             "S0 (%s) %s\nS1 (%s) %s\nS2 (%s) %s\nS3 (%s) %s\n"
             "S4a (%s) %s\nS4b (%s) %s\nS4c (%s) %s\nS4d (%s) %s\nS4e (%s) %s\nS4f (%s) %s\n"
             "ILK KOPUK HALKA: %s\n"
             "ONERILEN DUZELTME: %s\n",
             sc_okName(S0.ok), S0.why, sc_okName(S1.ok), S1.why,
             sc_okName(S2.ok), S2.why, sc_okName(S3.ok), S3.why,
             sc_okName(S4a.ok), S4a.why, sc_okName(S4b.ok), S4b.why,
             sc_okName(S4c.ok), S4c.why, sc_okName(S4d.ok), S4d.why,
             sc_okName(S4e.ok), S4e.why, sc_okName(S4f.ok), S4f.why,
             first, fix);
    sc_log("\n%s", block);
    if (sc_logf) { fclose(sc_logf); sc_logf = NULL; }
    if (sc_drv != INVALID_HANDLE_VALUE) { CloseHandle(sc_drv); sc_drv = INVALID_HANDLE_VALUE; }
    fputs(block, stdout);
    fflush(stdout);
    return 0;
}

/* ================= --findoffsets: hp/team offset kesfi =================
   Oyuncu entity'lerinde 0x00..0x200 arasi her 4 bayt alani tarar:
   - hp adayi: tum oyuncularda deger 1..100 ve 500ms sonra degisiyor (canli hp)
   - team adayi: tum oyuncularda deger 0..8, 2..3 farkli deger, zamanla sabit */
static int cmd_findoffsets(void)
{
    DWORD pid = pid_find_any();
    if (!pid) { puts("zula.exe yok"); return 2; }
    sc_pid = pid;
    sc_drv = drv_open();
    if (sc_drv == INVALID_HANDLE_VALUE) { puts("surucu yok"); return 1; }
    ZULA_GET_MODULE gm;
    memset(&gm, 0, sizeof(gm));
    gm.Pid = pid;
    wcsncpy_s(gm.ModuleName, L"acknex.dll", _TRUNCATE);
    DWORD ret = 0;
    if (!DeviceIoControl(sc_drv, IOCTL_ZULA_GET_MODULE, &gm, sizeof(gm),
                         &gm, sizeof(gm), &ret, NULL) || !gm.Base) {
        puts("acknex.dll yok");
        return 2;
    }
    sc_ack = gm.Base;

    FILE* lf = fopen("C:\\zula\\findoffsets.log", "w");
    #define FO(...) do { if (lf) { fprintf(lf, __VA_ARGS__); fflush(lf); } printf(__VA_ARGS__); } while (0)

    /* oyunculari topla (derin yuruyus) */
    uint32_t pl[32];
    char names[32][40];
    int np = 0;
    {
        uint32_t cur = sc_rd32(sc_ack + 0x273E80);
        for (int i = 0; i < 1024 && cur && cur >= 0x10000u && !(cur & 3u); i++) {
            uint8_t cls = (uint8_t)(sc_rd32((uint64_t)cur) >> 24);
            if (cls == 4 || cls == 5) {
                char nm[40];
                sc_model_name(cur, nm, sizeof(nm));
                if (sc_is_player_name(nm) && np < 32) {
                    pl[np] = cur;
                    snprintf(names[np], sizeof(names[0]), "%s", nm);
                    np++;
                }
            }
            uint32_t nxt = sc_rd32((uint64_t)cur + 4u);
            if (!nxt || nxt == cur) break;
            cur = nxt;
        }
    }
    FO("oyuncu entity=%d\n", np);
    for (int i = 0; i < np; i++) FO("  [%d] ptr=0x%08X %s\n", i, pl[i], names[i]);
    if (np < 3) { FO("yeterli oyuncu yok (min 3)\n"); if (lf) fclose(lf); return 2; }

    /* iki okuma: canli degisim tespiti icin */
    static uint32_t v1[32][1024], v2[32][1024];  /* 32 oyuncu x 1024 offset (4 bayt) */
    const int NOFF = 1024;                      /* 0x000..0xFFF */
    for (int o = 0; o < NOFF; o++)
        for (int i = 0; i < np; i++)
            v1[i][o] = sc_rd32((uint64_t)pl[i] + (uint32_t)(o * 4));
    Sleep(500);
    for (int o = 0; o < NOFF; o++)
        for (int i = 0; i < np; i++)
            v2[i][o] = sc_rd32((uint64_t)pl[i] + (uint32_t)(o * 4));

    FO("\n--- HP adaylari INT (>=%d/%% oyuncuda 0 veya 1..100; en az 2 farkli deger) ---\n", (np * 3) / 4);
    for (int o = 0; o < NOFF; o++) {
        int plausible = 0, changed = 0;
        uint32_t mn = 0xFFFFFFFF, mx = 0;
        uint32_t dv[8]; int nd = 0;
        for (int i = 0; i < np; i++) {
            uint32_t a = v1[i][o], b = v2[i][o];
            if (a == 0 || (a >= 1 && a <= 100)) plausible++;
            if (a != b) changed++;
            if (a < mn) mn = a;
            if (a > mx) mx = a;
            if (a >= 1 && a <= 100 && nd < 8) {
                bool seen = false;
                for (int k = 0; k < nd; k++) if (dv[k] == a) seen = true;
                if (!seen) dv[nd++] = a;
            }
        }
        if (plausible >= (np * 3) / 4 && (nd >= 2 || (nd == 1 && dv[0] >= 50)))
            FO("  hp(int)? +0x%03X  aralik=%u..%u  farkli=%d degisen=%d/%d\n", o * 4, mn, mx, nd, changed, np);
    }

    FO("\n--- HP adaylari FLOAT (cogunluk 0 veya 1<=f<=200; en az 2 farkli) ---\n");
    for (int o = 0; o < NOFF; o++) {
        int plausible = 0, changed = 0;
        float mn = 1e30f, mx = -1e30f;
        float dv[8]; int nd = 0;
        for (int i = 0; i < np; i++) {
            float a, b;
            memcpy(&a, &v1[i][o], 4);
            memcpy(&b, &v2[i][o], 4);
            bool okA = (a == 0.f || (a >= 1.f && a <= 200.f && isfinite(a)));
            if (okA) plausible++;
            if (v1[i][o] != v2[i][o]) changed++;
            if (okA && a >= 1.f && a < mn) mn = a;
            if (okA && a > mx && a <= 200.f) mx = a;
            if (okA && a >= 1.f && nd < 8) {
                bool seen = false;
                for (int k = 0; k < nd; k++) if (dv[k] == a) seen = true;
                if (!seen) dv[nd++] = a;
            }
        }
        if (plausible >= (np * 3) / 4 && (nd >= 2 || (nd == 1 && dv[0] >= 50.f)))
            FO("  hp(float)? +0x%03X  aralik=%.1f..%.1f  farkli=%d degisen=%d/%d\n", o * 4, mn, mx, nd, changed, np);
    }

    FO("\n--- MODEL STRUCT HP taramasi (entity+0x260 -> +0x00..+0xFC, int 1..100) ---\n");
    {
        const int MNO = 64;
        static uint32_t m1[32][64], m2[32][64];
        for (int o = 0; o < MNO; o++)
            for (int i = 0; i < np; i++) {
                uint32_t mp = sc_rd32((uint64_t)pl[i] + 0x260);
                m1[i][o] = (mp >= 0x10000u) ? sc_rd32((uint64_t)mp + (uint32_t)(o * 4)) : 0;
            }
        Sleep(400);
        for (int o = 0; o < MNO; o++)
            for (int i = 0; i < np; i++) {
                uint32_t mp = sc_rd32((uint64_t)pl[i] + 0x260);
                m2[i][o] = (mp >= 0x10000u) ? sc_rd32((uint64_t)mp + (uint32_t)(o * 4)) : 0;
            }
        for (int o = 0; o < MNO; o++) {
            int inRange = 0, changed = 0;
            uint32_t mn = 0xFFFFFFFF, mx = 0;
            for (int i = 0; i < np; i++) {
                uint32_t a = m1[i][o], b = m2[i][o];
                if (a >= 1 && a <= 100 && b >= 1 && b <= 100) inRange++;
                if (a != b) changed++;
                if (a < mn) mn = a;
                if (a > mx) mx = a;
            }
            if (inRange == np)
                FO("  hp(model)? +0x%03X  aralik=%u..%u  degisen=%d/%d\n", o * 4, mn, mx, changed, np);
        }
        /* model struct bayt taramasi */
        FO("\n--- MODEL STRUCT BYTE tarama (entity+0x260, bayt offseti 0..0xFC) ---\n");
        {
            const int MB = 0x100;
            static unsigned char mb1[32][0x100], mb2[32][0x100];
            for (int i = 0; i < np; i++) {
                unsigned char tmp[0x100];
                memset(tmp, 0, sizeof(tmp));
                uint32_t mp = sc_rd32((uint64_t)pl[i] + 0x260);
                if (mp >= 0x10000u) sc_read((uint64_t)mp, tmp, sizeof(tmp));
                memcpy(mb1[i], tmp, sizeof(tmp));
            }
            Sleep(400);
            for (int i = 0; i < np; i++) {
                unsigned char tmp[0x100];
                memset(tmp, 0, sizeof(tmp));
                uint32_t mp = sc_rd32((uint64_t)pl[i] + 0x260);
                if (mp >= 0x10000u) sc_read((uint64_t)mp, tmp, sizeof(tmp));
                memcpy(mb2[i], tmp, sizeof(tmp));
            }
            for (int o = 0; o < MB; o++) {
                int inRange = 0, changed = 0;
                unsigned mn = 255, mx = 0;
                for (int i = 0; i < np; i++) {
                    unsigned char a = mb1[i][o], b = mb2[i][o];
                    if (a >= 1 && a <= 100 && b >= 1 && b <= 100) inRange++;
                    if (a != b) changed++;
                    if (a < mn) mn = a;
                    if (a > mx) mx = a;
                }
                if (inRange == np && (changed >= 1 || mn != mx))
                    FO("  hp(model-byte)? +0x%03X  aralik=%u..%u  degisen=%d/%d\n", o, mn, mx, changed, np);
            }
        }
    }

    FO("\n--- TEAM adaylari (tum oyuncularda 0..32, en fazla 4 farkli deger, sabit) ---\n");
    for (int o = 0; o < NOFF; o++) {
        int smallCnt = 0;
        uint32_t vals[32];
        for (int i = 0; i < np; i++) {
            uint32_t a = v1[i][o], b = v2[i][o];
            if (a <= 32 && b <= 32 && a == b) smallCnt++;
            vals[i] = a;
        }
        if (smallCnt != np) continue;
        int distinct = 0;
        uint32_t dv[4] = { 0 };
        for (int i = 0; i < np && distinct < 4; i++) {
            bool seen = false;
            for (int k = 0; k < distinct; k++) if (dv[k] == vals[i]) seen = true;
            if (!seen) dv[distinct++] = vals[i];
        }
        if (distinct >= 1 && distinct <= 4) {
            FO("  team? +0x%03X  farkli=%d :", o * 4, distinct);
            for (int k = 0; k < distinct; k++) FO(" %u", dv[k]);
            FO("\n");
            if (distinct >= 2) {
                for (int i = 0; i < np; i++)
                    FO("      [%d] %-24s = %u\n", i, names[i], vals[i]);
            }
        }
    }
    FO("\n--- BYTE HP taramasi (her bayt offseti 0..0xFFF, cogunluk 0 veya 1..100) ---\n");
    {
        const int BOFF = 0x1000;
        static unsigned char b1[32][0x1000], b2[32][0x1000];
        for (int i = 0; i < np; i++) {
            unsigned char tmp[0x1000];
            memset(tmp, 0, sizeof(tmp));
            sc_read((uint64_t)pl[i], tmp, sizeof(tmp));
            memcpy(b1[i], tmp, sizeof(tmp));
        }
        Sleep(400);
        for (int i = 0; i < np; i++) {
            unsigned char tmp[0x1000];
            memset(tmp, 0, sizeof(tmp));
            sc_read((uint64_t)pl[i], tmp, sizeof(tmp));
            memcpy(b2[i], tmp, sizeof(tmp));
        }
        for (int o = 0; o < BOFF; o++) {
            int plausible = 0, changed = 0;
            unsigned mn = 255, mx = 0;
            unsigned char dv[8]; int nd = 0;
            for (int i = 0; i < np; i++) {
                unsigned char a = b1[i][o], b = b2[i][o];
                if (a == 0 || (a >= 1 && a <= 100)) plausible++;
                if (a != b) changed++;
                if (a < mn) mn = a;
                if (a > mx) mx = a;
                if (a >= 1 && a <= 100 && nd < 8) {
                    bool seen = false;
                    for (int k = 0; k < nd; k++) if (dv[k] == a) seen = true;
                    if (!seen) dv[nd++] = a;
                }
            }
            if (plausible >= (np * 3) / 4 && (nd >= 2 || (nd == 1 && dv[0] >= 50)))
                FO("  hp(byte)? +0x%03X  aralik=%u..%u  farkli=%d degisen=%d/%d\n", o, mn, mx, nd, changed, np);
        }
        FO("\n--- BYTE TEAM taramasi (her bayt offseti, 0..8, 2..4 farkli, sabit) ---\n");
        for (int o = 0; o < BOFF; o++) {
            int smallCnt = 0;
            unsigned char vals[32];
            for (int i = 0; i < np; i++) {
                unsigned char a = b1[i][o], b = b2[i][o];
                if (a <= 8 && b <= 8 && a == b) smallCnt++;
                vals[i] = a;
            }
            if (smallCnt != np) continue;
            int distinct = 0;
            unsigned char dv[8] = { 0 };
            for (int i = 0; i < np && distinct < 8; i++) {
                bool seen = false;
                for (int k = 0; k < distinct; k++) if (dv[k] == vals[i]) seen = true;
                if (!seen) dv[distinct++] = vals[i];
            }
            if (distinct >= 2 && distinct <= 4) {
                FO("  team(byte)? +0x%03X  farkli=%d :", o, distinct);
                for (int k = 0; k < distinct; k++) FO(" %u", dv[k]);
                FO("\n");
                for (int i = 0; i < np && i < 8; i++)
                    FO("      [%d] %-24s = %u\n", i, names[i], vals[i]);
            }
        }
    }
    FO("\nbitti (findoffsets.log)\n");
    if (lf) fclose(lf);
    if (sc_drv != INVALID_HANDLE_VALUE) { CloseHandle(sc_drv); sc_drv = INVALID_HANDLE_VALUE; }
    return 0;
}

/* ================= --hpfind: hp offset kesfi (snapshot -> diff) =================
   GOREV: hedef entity 0x00..0x5FC (4 bayt adim) "spawn" aninda snap'lenir,
   200 ms'de bir okunur. Aday alani TAM sirayi gecmeli:
       dolu (>=50)  ->  olum (<=5)  ->  tekrar dolu (>=50)
   Bunu yapan alan hpOff'tur, hpfind.log'a yazilir. offsets.ini'de hpOff
   BOS kalir (fail-closed); bulunan deger elle eklenir.
   Mac icinde bir kez olmeniz / respawn olmaniz gerekir. */
#define HPF_NOFF   384            /* 0x000..0x5FC, 4 bayt adim */
#define HPF_POLL   200            /* ms */
#define HPF_DUR    300000         /* 5 dk gozlem */

static bool hpf_valid_ent(uint32_t p)
{
    if (p < 0x10000u || (p & 3u)) return false;
    uint8_t cls = (uint8_t)(sc_rd32((uint64_t)p) >> 24);
    if (cls != 4 && cls != 5) return false;
    uint32_t mdl = sc_rd32((uint64_t)p + 0x260u);
    return mdl >= 0x10000u;
}

static uint32_t hpf_acquire(char* name, size_t cap)
{
    /* 1) kendimiz: bize hasar gelir, respawn'da hp geri doner */
    uint64_t ev = sc_ack + 0x251770u;            /* ENGINE_VARS */
    uint32_t me = sc_rd32(ev + 0x928u);           /* EV_ME */
    if (hpf_valid_ent(me)) { snprintf(name, cap, "kendi(EN)"); return me; }
    uint32_t pl = sc_rd32(ev + 0x9B4u);           /* EV_PLAYER */
    if (hpf_valid_ent(pl)) { snprintf(name, cap, "EN"); return pl; }
    /* 2) liste ilk oyuncusu */
    uint32_t cur = sc_rd32(sc_ack + 0x273E80u);
    for (int i = 0; i < 1024 && cur && cur >= 0x10000u && !(cur & 3u); i++) {
        uint8_t cls = (uint8_t)(sc_rd32((uint64_t)cur) >> 24);
        if (cls == 4 || cls == 5) {
            char nm[40];
            sc_model_name(cur, nm, sizeof(nm));
            if (sc_is_player_name(nm)) {
                snprintf(name, cap, "%s", nm);
                return cur;
            }
        }
        uint32_t nxt = sc_rd32((uint64_t)cur + 4u);
        if (!nxt || nxt == cur) break;
        cur = nxt;
    }
    return 0;
}

static int hpf_score_u(uint32_t snapV, uint32_t mn, uint32_t mx)
{
    int s = 0;
    if (mn == 0) s += 3; else if (mn <= 5) s += 2;   /* oluma dustu */
    if (mx >= 90) s += 2; else if (mx >= 50) s += 1; /* tam dolum */
    if (snapV >= 50) s += 1;                          /* spawn'da doluydu */
    if (mx >= mn + 40) s += 1;                        /* genis hareket */
    return s;
}

static int hpf_score_f(float snapV, float mn, float mx)
{
    int s = 0;
    if (mn <= 0.f) s += 3; else if (mn <= 5.f) s += 2;
    if (mx >= 90.f) s += 2; else if (mx >= 50.f) s += 1;
    if (snapV >= 50.f) s += 1;
    if (mx >= mn + 40.f) s += 1;
    return s;
}

static int cmd_hpfind(void)
{
    DWORD pid = pid_find_any();
    if (!pid) { puts("zula.exe yok"); return 2; }
    sc_pid = pid;
    sc_drv = drv_open();
    if (sc_drv == INVALID_HANDLE_VALUE) { puts("surucu yok"); return 1; }
    ZULA_GET_MODULE gm;
    memset(&gm, 0, sizeof(gm));
    gm.Pid = pid;
    wcsncpy_s(gm.ModuleName, L"acknex.dll", _TRUNCATE);
    DWORD ret = 0;
    if (!DeviceIoControl(sc_drv, IOCTL_ZULA_GET_MODULE, &gm, sizeof(gm),
                         &gm, sizeof(gm), &ret, NULL) || !gm.Base) {
        puts("acknex.dll yok");
        return 2;
    }
    sc_ack = gm.Base;

    FILE* lf = fopen("C:\\zula\\hpfind.log", "w");
    #define HF(...) do { if (lf) { fprintf(lf, __VA_ARGS__); fflush(lf); } printf(__VA_ARGS__); } while (0)

    static uint32_t snapU[HPF_NOFF], prevU[HPF_NOFF];
    static uint32_t minU[HPF_NOFF], maxU[HPF_NOFF];
    static float    minF[HPF_NOFF], maxF[HPF_NOFF];
    static uint8_t  phI[HPF_NOFF], phF[HPF_NOFF];  /* 0=bas 1=dolu 2=olum 3=dondu */
    static uint8_t  okI[HPF_NOFF], okF[HPF_NOFF];  /* aralik gecerli (0 = elendi) */
    static uint8_t  nPoll[HPF_NOFF];
    static uint8_t  repI[HPF_NOFF], repF[HPF_NOFF];/* aday raporlandi */

    for (int o = 0; o < HPF_NOFF; o++) {
        snapU[o] = prevU[o] = 0;
        minU[o] = 0xFFFFFFFFu; maxU[o] = 0;
        minF[o] = 1e30f; maxF[o] = -1e30f;
        phI[o] = phF[o] = 0;
        okI[o] = okF[o] = 1;
        nPoll[o] = 0;
        repI[o] = repF[o] = 0;
    }

    HF("hpfind pid=%lu ack=0x%llX aralik=0x000..0x5FC adim=4 poll=%dms sure=%ds\n",
       pid, (unsigned long long)sc_ack, HPF_POLL, HPF_DUR / 1000);
    HF("beklenen sira: hp 100->0 (olum) -> 100 (respawn)\n");

    uint32_t target = 0;
    char tname[48] = "";
    uint64_t t0 = GetTickCount64();
    int polls = 0, acqN = 0, doneN = 0;
    int bestOff = -1, bestFloat = 0, bestScore = 0;

    while (GetTickCount64() - t0 < HPF_DUR) {
        /* hedef: ilk bulustan sonra gecerlilik her poll'de kontrol */
        if (!target || !hpf_valid_ent(target)) {
            uint32_t t = hpf_acquire(tname, sizeof(tname));
            if (!t) { Sleep(500); continue; }
            target = t;
            acqN++;
            for (int o = 0; o < HPF_NOFF; o++) {
                snapU[o] = prevU[o] = sc_rd32((uint64_t)target + (uint32_t)(o * 4));
            }
            HF("hedef #%d ptr=0x%08X %s snapshot alindi\n",
               acqN, target, tname);
        }

        Sleep(HPF_POLL);
        polls++;

        for (int o = 0; o < HPF_NOFF; o++) {
            uint32_t v = sc_rd32((uint64_t)target + (uint32_t)(o * 4));
            if (nPoll[o] < 255) nPoll[o]++;

            /* INT yorumu: 0..200 arasi makul sayi (aralik disi -> elenir) */
            if (okI[o]) {
                if (v > 200u) {
                    okI[o] = 0;
                } else {
                    if (v < minU[o]) minU[o] = v;
                    if (v > maxU[o]) maxU[o] = v;
                    if (phI[o] == 0)      { if (v >= 50u) phI[o] = 1; }
                    else if (phI[o] == 1) { if (v <= 5u)  phI[o] = 2; }
                    else if (phI[o] == 2) { if (v >= 50u) phI[o] = 3; }
                }
            }
            /* FLOAT yorumu: 0..200 arasi sonlu float */
            if (okF[o]) {
                float f;
                memcpy(&f, &v, 4);
                if (!isfinite(f) || f < 0.f || f > 200.f) {
                    okF[o] = 0;
                } else {
                    if (f < minF[o]) minF[o] = f;
                    if (f > maxF[o]) maxF[o] = f;
                    if (phF[o] == 0)      { if (f >= 50.f) phF[o] = 1; }
                    else if (phF[o] == 1) { if (f <= 5.f)  phF[o] = 2; }
                    else if (phF[o] == 2) { if (f >= 50.f) phF[o] = 3; }
                }
            }
            prevU[o] = v;
        }

        /* aday sirasi tamamlanmissa raporla + skor guncelle */
        for (int o = 0; o < HPF_NOFF; o++) {
            if (phI[o] == 3 && !repI[o] && okI[o] && nPoll[o] >= 8) {
                repI[o] = 1; doneN++;
                int sc = hpf_score_u(snapU[o], minU[o], maxU[o]);
                HF("aday(int)  +0x%03X snap=%u min=%u max=%u poll=%u skor=%d\n",
                   o * 4, snapU[o], minU[o], maxU[o], nPoll[o], sc);
                if (sc > bestScore) { bestScore = sc; bestOff = o * 4; bestFloat = 0; }
            }
            if (phF[o] == 3 && !repF[o] && okF[o] && nPoll[o] >= 8) {
                repF[o] = 1; doneN++;
                float sv;
                uint32_t sb = snapU[o];
                memcpy(&sv, &sb, 4);
                int sc = hpf_score_f(sv, minF[o], maxF[o]);
                HF("aday(float) +0x%03X snap=%.1f min=%.1f max=%.1f poll=%u skor=%d\n",
                   o * 4, sv, minF[o], maxF[o], nPoll[o], sc);
                if (sc > bestScore) { bestScore = sc; bestOff = o * 4; bestFloat = 1; }
            }
        }

        /* guclu aday erken cikis (olum+dolum+spawn = 6) */
        if (bestScore >= 6) break;

        if ((polls % 5) == 0)   /* 1 sn'de bir ilerleme */
            HF("... poll=%d hedef=0x%08X aday=%d enIyi=%d\n",
               polls, target, doneN, bestScore);
    }

    HF("\n--- SONUC ---\n");
    if (bestOff >= 0 && bestScore >= 4) {
        HF("hpOff=0x%03X (%s skor=%d)\n", bestOff,
           bestFloat ? "float" : "int", bestScore);
        HF("offsets.ini'ye elle ekleyin: hpOff=0x%03X\n", bestOff);
        HF("not: birden fazla aday varsa skoru yuksek olan secildi\n");
    } else {
        HF("hpOff BULUNAMADI (skor<4 veya sira tamamlanmadi)\n");
        HF("tekrar deneyin: mac icinde olup respawn bekleyin\n");
    }
    if (lf) fclose(lf);
    if (sc_drv != INVALID_HANDLE_VALUE) { CloseHandle(sc_drv); sc_drv = INVALID_HANDLE_VALUE; }
    return (bestOff >= 0 && bestScore >= 4) ? 0 : 2;
}

/* ================= main ================= */
int main(int argc, char** argv)
{
    bool console = false;
    DWORD explicitPid = 0;

    SetConsoleTitleW(L"zula - sithra");

    for (int i = 1; i < argc; i++) {
        if (_stricmp(argv[i], "--console") == 0) console = true;
        else if (_stricmp(argv[i], "--selfcheck") == 0) return cmd_selfcheck();
        else if (_stricmp(argv[i], "--findoffsets") == 0) return cmd_findoffsets();
        else if (_stricmp(argv[i], "--hpfind") == 0) return cmd_hpfind();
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
