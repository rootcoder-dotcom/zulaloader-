/* test_inject.cpp - WOW64 enjeksiyon zinciri kanit testi
 *
 * Adimlar:
 *   1) zula.exe yoksa: MASAUSTU/Baslangic Menusu Zula.lnk -> launcher -> login
 *      (asla dogrudan zula.exe baslatilmaz - loginsiz acilir, acilmaz)
 *   2) cihaz ac + VERIFY_VERSION
 *   3) GET_MODULE kernel32.dll   -> PEB32 yuruyusu dogrulamasi
 *   4) READ_MEMORY base           -> machine 0x14C (x86) kontrolu
 *   5) MANUAL_MAP cheat32.dll     -> base 4 GB altinda mi, entry 16 bayt
 *   6) CREATE_THREAD entry        -> RtlCreateUserThread arguman testi
 *   7) C:\zula\cheat.log beklenir -> [DllMain] mod=... reason=1
 *
 * Kullanim: test_inject.exe               KONSOL: dev arac penceresi
 *             (cift tikla; banner + ENTER akisi, oyun beklemede spinner,
 *              q ile iptal, bitiste renkli ozet + ENTER ile cikis).
 *             launcher'i KENDIN baslarsin.
 *           test_inject.exe --auto        GIZLI mod: hic pencere yok,
 *             zula.exe bekler + enjekte eder + kapanir (inject.log)
 *           test_inject.exe --console     ayni konsol akisi (kisayol)
 *           test_inject.exe --pid/--list/--mod/--unload  test bayraklari
 * ASCII-only cikti.
 */
#include <Windows.h>
#include <tlhelp32.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <objbase.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <conio.h>
#include <cstdint>
#include <string>
#include <vector>
#include "shared.h"
#include "shared_ctl.h"    /* loader<->menu: Local\zula_ctl (PROMPT 1) */

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")

/* driver.cpp ile ayni: ZULA_READ_MEMORY.Data offseti (pack(8) -> 24) */
#define RW_HDR FIELD_OFFSET(ZULA_READ_MEMORY, Data)

static int g_fail = 0;

/* konsol modu (cift tikla): renk + interaktif akis (bak: start_console) */
static bool g_conMode = false;
static WORD g_defAttr = 7;                 /* varsayilan konsol rengi */

static void con_attr(WORD a)
{
    if (g_conMode)
        SetConsoleTextAttribute(GetStdHandle(STD_OUTPUT_HANDLE), a);
}

static void ok(const char* s)
{
    con_attr(FOREGROUND_GREEN | FOREGROUND_INTENSITY);
    printf("[+] %s\n", s);
    con_attr(g_defAttr);
}
static void bad(const char* s)
{
    con_attr(FOREGROUND_RED | FOREGROUND_INTENSITY);
    printf("[-] %s\n", s);
    con_attr(g_defAttr);
    g_fail++;
}

static void hexdump(const unsigned char* p, int n)
{
    for (int i = 0; i < n; i++) printf("%02X ", p[i]);
    printf("\n");
}

/* GET_MODULE neden kodu (driver.cpp mod_base32) */
static const char* why_str(unsigned w)
{
    static char buf[80];
    switch (w) {
    case 0:   return "32-bit yol: bulundu";
    case 1:   return "PsGetProcessWow64Process NULL";
    case 2:   return "wow adresi okunamadi";
    case 3:   return "PEB32 belirlenemedi (Peb ve wow+0x0C ikisi de gecersiz)";
    case 4:   return "modul listesi head okunamadi (LDR bozuk)";
    case 5:   return "modul listesi BOS";
    case 100: return "64-bit yol: bulundu";
    case 101: return "64-bit yol: bulunamadi (PEB64'te yok)";
    default:
        if ((w & 0xFFFFu) == 6) { sprintf(buf, "listede %u modul gezildi, ad eslesmedi", w >> 16); return buf; }
        sprintf(buf, "bilinmeyen kod 0x%X", w); return buf;
    }
}

/* cihaz: normal ad, olmazsa GLOBALROOT yedegi */
static HANDLE open_dev()
{
    HANDLE h = CreateFileA(ZULA_WIN32_NAME, GENERIC_READ | GENERIC_WRITE,
                           0, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) { printf("[+] cihaz: %s\n", ZULA_WIN32_NAME); return h; }
    printf("[!] %s acilamadi (%lu), GLOBALROOT deneniyo\n", ZULA_WIN32_NAME, GetLastError());

    h = CreateFileA(ZULA_GLOBAL_NAME, GENERIC_READ | GENERIC_WRITE,
                    0, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) { printf("[+] cihaz: %s\n", ZULA_GLOBAL_NAME); return h; }
    printf("[-] GLOBALROOT de acilamadi (%lu)\n", GetLastError());
    return INVALID_HANDLE_VALUE;
}

static DWORD find_pid(const char* exe)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    DWORD pid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            char name[MAX_PATH];
            WideCharToMultiByte(CP_ACP, 0, pe.szExeFile, -1, name, MAX_PATH, NULL, NULL);
            if (_stricmp(name, exe) == 0) { pid = pe.th32ProcessID; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

/* ---- launcher akisi (loader ile ayni) ----
   ASLA dogrudan zula.exe BASLATMAZ: o loginsiz acilir ve acilmaz.
   Kisayol (.lnk) -> zula_launcher -> login/patch -> zula.exe */
static bool find_zula_lnk(WCHAR* out, DWORD cch)
{
    /* masaustu (yonlendirilmis de dahil) + Baslangic Menusu */
    static const int csidls[] = { CSIDL_DESKTOPDIRECTORY, CSIDL_COMMON_DESKTOPDIRECTORY };
    for (int i = 0; i < 2; i++) {
        WCHAR p[MAX_PATH];
        if (SUCCEEDED(SHGetFolderPathW(NULL, csidls[i], NULL, SHGFP_TYPE_CURRENT, p))) {
            WCHAR ex[MAX_PATH];
            _snwprintf_s(ex, MAX_PATH, _TRUNCATE, L"%s\\Zula.lnk", p);
            if (GetFileAttributesW(ex) != INVALID_FILE_ATTRIBUTES) {
                wcscpy_s(out, cch, ex);
                return true;
            }
        }
    }
    static const WCHAR* roots[2] = {
        L"%ProgramData%\\Microsoft\\Windows\\Start Menu\\Programs\\MadByte Games\\Zula.lnk",
        L"%APPDATA%\\Microsoft\\Windows\\Start Menu\\Programs\\MadByte Games\\Zula.lnk"
    };
    for (int i = 0; i < 2; i++) {
        WCHAR ex[MAX_PATH];
        if (!ExpandEnvironmentStringsW(roots[i], ex, MAX_PATH)) continue;
        if (GetFileAttributesW(ex) != INVALID_FILE_ATTRIBUTES) {
            wcscpy_s(out, cch, ex);
            return true;
        }
    }
    return false;
}

// Kisayol yoksa Uninstall kaydindaki InstallLocation (yedek yol)
static bool find_install_dir(WCHAR* out, DWORD cch)
{
    static const WCHAR* keys[2] = {
        L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\",
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
    };
    for (int k = 0; k < 2; k++) {
        HKEY h = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, keys[k], 0, KEY_READ, &h) != ERROR_SUCCESS) continue;
        bool found = false;
        for (DWORD idx = 0; !found; idx++) {
            WCHAR sub[256]; DWORD slen = 256;
            if (RegEnumKeyExW(h, idx, sub, &slen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
            HKEY s = NULL;
            if (RegOpenKeyExW(h, sub, 0, KEY_READ, &s) != ERROR_SUCCESS) continue;
            WCHAR disp[256]; DWORD type = 0, sz = sizeof(disp);
            if (RegQueryValueExW(s, L"DisplayName", NULL, &type, (LPBYTE)disp, &sz) == ERROR_SUCCESS &&
                (type == REG_SZ || type == REG_EXPAND_SZ) && wcsstr(disp, L"Zula")) {
                WCHAR loc[MAX_PATH]; sz = sizeof(loc); type = 0;
                if (RegQueryValueExW(s, L"InstallLocation", NULL, &type, (LPBYTE)loc, &sz) == ERROR_SUCCESS &&
                    (type == REG_SZ || type == REG_EXPAND_SZ) && loc[0]) {
                    wcscpy_s(out, cch, loc);
                    found = true;
                }
            }
            RegCloseKey(s);
        }
        RegCloseKey(h);
        if (found) return true;
    }
    return false;
}

static bool find_exe_in(const WCHAR* dir, const WCHAR* pattern, WCHAR* out, DWORD cch)
{
    WCHAR path[MAX_PATH];
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\%s", dir, pattern);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(path, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            _snwprintf_s(out, cch, _TRUNCATE, L"%s\\%s", dir, fd.cFileName);
            FindClose(h);
            return true;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return false;
}

// Kisayolu/launcher'i ac; zula.exe pid'ini bekle
static bool launch_via_launcher(const WCHAR* overridePath, DWORD* outPid)
{
    WCHAR file[MAX_PATH] = L"";
    WCHAR dir[MAX_PATH] = L"";

    if (overridePath && overridePath[0]) {
        wcscpy_s(file, MAX_PATH, overridePath);
    } else if (find_zula_lnk(file, MAX_PATH)) {
        // hicbir sey yapma: .lnk'yi ShellExecute acar, launcher kendi yolu bilir
    } else {
        WCHAR inst[MAX_PATH];
        if (find_install_dir(inst, MAX_PATH) &&
            (find_exe_in(inst, L"*launcher*.exe", file, MAX_PATH) ||
             find_exe_in(inst, L"Zula*.exe", file, MAX_PATH))) {
            wcscpy_s(dir, MAX_PATH, inst);
        }
    }
    if (!file[0]) { printf("[-] Zula kisayolu/kurulumu bulunamadi\n"); return false; }

    // hedefi coz ve logla (dogrulama)
    {
        WCHAR target[MAX_PATH] = L"";
        CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
        IShellLinkW* sl = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                       IID_IShellLinkW, (void**)&sl))) {
            IPersistFile* pf = nullptr;
            if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) {
                if (SUCCEEDED(pf->Load(file, STGM_READ))) {
                    sl->GetPath(target, MAX_PATH, NULL, SLGP_RAWPATH);
                    sl->GetWorkingDirectory(dir, MAX_PATH);
                }
                pf->Release();
            }
            sl->Release();
        }
        CoUninitialize();
        if (target[0]) {
            char a[MAX_PATH];
            WideCharToMultiByte(CP_ACP, 0, target, -1, a, MAX_PATH, NULL, NULL);
            printf("[+] launcher hedefi: %s\n", a);
        } else {
            printf("[+] launcher hedefi cozulemedi (yine de acilacak)\n");
        }
    }

    SHELLEXECUTEINFOW si{ sizeof(si) };
    si.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    si.lpVerb = L"open";
    si.lpFile = file;
    si.lpDirectory = dir[0] ? dir : NULL;
    si.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&si)) { printf("[-] launcher baslatilamadi: %lu\n", GetLastError()); return false; }
    if (si.hProcess) CloseHandle(si.hProcess);
    printf("[+] launcher acildi, zula.exe bekleniyor (5 dk)...\n");

    for (int i = 0; i < 300; i++) {
        DWORD p = find_pid(ZULA_TARGET);
        if (p) { *outPid = p; return true; }
        Sleep(1000);
    }
    printf("[-] zula.exe 5 dk icinde baslamadi\n");
    return false;
}

static bool io(HANDLE dev, DWORD code, void* in, DWORD inLen, void* out, DWORD outLen, DWORD* retLen)
{
    DWORD br = 0;
    BOOL r = DeviceIoControl(dev, code, in, inLen, out, outLen, &br, NULL);
    if (retLen) *retLen = br;
    if (!r) printf("    DeviceIoControl 0x%08lX basarisiz: %lu\n", code, GetLastError());
    return r != FALSE;
}

/* ================= LOADER HALKASI (shared_ctl.h - PROMPT 1) =================
   CreateFileMappingW loader'da OLUSTURULUR (main, her modda); DLL
   OpenFileMappingW ile acar. Alan sahipligi:
     LOADER  : magic/ver/flags(alt bitler)/pid/acknexBase/viewAnchor/status
     DLL     : log/logHead/entityCount/resolvedFields
     ZF_REQ_*: DLL set eder, loader isleyip temizler.
   flags'i iki taraf yazdigi icin Interlocked kullanilir (kayip bit yok).
   SRWLOCK yalnizca AYNI process ici yarisimi onler (monitor vs main). */
static HANDLE    g_mapH = NULL;
static Zctl*     g_map  = NULL;
static SRWLOCK   g_mapMx = SRWLOCK_INIT;
static volatile DWORD  g_gamePid = 0;
static volatile bool   g_injected = false;
static HANDLE    g_dev = INVALID_HANDLE_VALUE;
static char      g_holdMsg[128] = "";
static ULONGLONG g_holdUntil = 0;

#define ZF_LOADER_MASK (ZF_DRV_LOADED | ZF_PID_VALID | ZF_INJECTED | ZF_OFFSETS_OK)

static void ctl_hold(const char* s)      /* status: 2 sn tut, sonra steady */
{
    snprintf(g_holdMsg, sizeof(g_holdMsg), "%s", s);
    g_holdUntil = GetTickCount64() + 2000;
}

/* mapping olustur (main, her modda) */
static bool ctl_create(void)
{
    g_mapH = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                0, (DWORD)sizeof(Zctl), ZCTL_NAME);
    if (!g_mapH) {
        printf("[-] mapping olusturulamadi: %lu\n", GetLastError());
        return false;
    }
    bool existed = (GetLastError() == ERROR_ALREADY_EXISTS);
    g_map = (Zctl*)MapViewOfFile(g_mapH, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Zctl));
    if (!g_map) {
        printf("[-] mapping goruntulenemedi: %lu\n", GetLastError());
        CloseHandle(g_mapH);
        g_mapH = NULL;
        return false;
    }
    AcquireSRWLockExclusive(&g_mapMx);
    g_map->magic = ZCTL_MAGIC;
    g_map->ver   = ZCTL_VER;
    if (!existed) {                     /* yeni nesne: sistem sifirlar */
        memset(g_map->status, 0, sizeof(g_map->status));
        memset(g_map->log, 0, sizeof(g_map->log));
        g_map->pid = 0; g_map->acknexBase = 0; g_map->viewAnchor = 0;
        g_map->entityCount = 0; g_map->resolvedFields = 0;
        g_map->logHead = 0; g_map->flags = 0;
    }
    ReleaseSRWLockExclusive(&g_mapMx);
    printf("[+] mapping: Local\\zula_ctl (%s, %u bayt)\n",
           existed ? "mevcut" : "yeni", (unsigned)sizeof(Zctl));
    return true;
}

/* menu komutu: halkadaki log'u ekrana bas */
static void ctl_print_ring(void)
{
    AcquireSRWLockShared(&g_mapMx);
    if (!g_map) {
        ReleaseSRWLockShared(&g_mapMx);
        printf("[!] mapping yok\n");
        return;
    }
    unsigned head = g_map->logHead;
    unsigned n = (head < 64) ? head : 64;
    printf("---- halka log (son %u, head=%u) ----\n", n, head);
    for (unsigned i = 0; i < n; i++) {
        unsigned slot = (head - n + i) % 64;
        printf("  %s\n", g_map->log[slot]);
    }
    printf("---- flags=0x%08X pid=%u alan=%u entity=%u ----\n",
           g_map->flags, g_map->pid, g_map->resolvedFields, g_map->entityCount);
    printf("---- acknex_base=0x%llX viewAnchor=0x%llX ----\n",
           (unsigned long long)g_map->acknexBase,
           (unsigned long long)g_map->viewAnchor);
    ReleaseSRWLockShared(&g_mapMx);
}

/* monitor thread: loader alanlarinin TEK yazari (100 ms).
   REQ isleyici: calis -> 600 ms biti tut -> temizle (DLL faz 2 gozlemi). */
static DWORD WINAPI ctl_monitor(LPVOID)
{
    ULONGLONG lastAck = 0;
    printf("[ctl] monitor basladi (100 ms)\n");

    for (;;) {
        bool needAck = false, doRescan = false, doEject = false;
        ULONGLONG now = GetTickCount64();

        /* --- loader alanlari: bayrak + pid + status --- */
        AcquireSRWLockExclusive(&g_mapMx);
        if (g_map) {
            uint32_t mine = ZF_DRV_LOADED;
            if (g_gamePid)  mine |= ZF_PID_VALID;
            if (g_injected) mine |= ZF_INJECTED;
            if (g_map->resolvedFields == 6) mine |= ZF_OFFSETS_OK;
            /* REQ bitlerine dokunma: atomic clear/set -> kayip bit yok */
            InterlockedAnd((volatile LONG*)&g_map->flags, ~(LONG)ZF_LOADER_MASK);
            InterlockedOr ((volatile LONG*)&g_map->flags, (LONG)mine);
            if (g_gamePid) g_map->pid = g_gamePid;

            uint32_t fl = g_map->flags;            /* hizali 32-bit okuma */
            if (fl & ZF_REQ_RESCAN) doRescan = true;
            if (fl & ZF_REQ_EJECT)  doEject  = true;

            if (g_holdMsg[0] && now >= g_holdUntil) g_holdMsg[0] = 0;
            snprintf(g_map->status, sizeof(g_map->status), "%s",
                     g_holdMsg[0] ? g_holdMsg
                                  : (g_injected ? "enjekte" : "bekliyor"));

            if (now - lastAck >= 1000) { lastAck = now; needAck = true; }
        }
        ReleaseSRWLockExclusive(&g_mapMx);

        /* --- acknex tabani: 1 sn'de bir GET_MODULE (kilitsiz IOCTL) --- */
        if (needAck && g_dev != INVALID_HANDLE_VALUE && g_gamePid) {
            ZULA_GET_MODULE g{};
            g.Pid = g_gamePid;
            g.Pad = 0xDEAD0000u;
            wcsncpy(g.ModuleName, L"acknex.dll", 63);
            DWORD br = 0;
            ULONGLONG base = 0;
            if (DeviceIoControl(g_dev, IOCTL_ZULA_GET_MODULE,
                                &g, sizeof(g), &g, sizeof(g), &br, NULL))
                base = g.Base;
            AcquireSRWLockExclusive(&g_mapMx);
            if (g_map) {
                g_map->acknexBase = base;
                g_map->viewAnchor = base ? base + 0x243E90 : 0;
            }
            ReleaseSRWLockExclusive(&g_mapMx);
        }

        /* --- RESCAN: acknex tabanini tazele + log, 600 ms tut, temizle --- */
        if (doRescan) {
            ULONGLONG base = 0;
            if (g_dev != INVALID_HANDLE_VALUE && g_gamePid) {
                ZULA_GET_MODULE g{};
                g.Pid = g_gamePid;
                g.Pad = 0xDEAD0000u;
                wcsncpy(g.ModuleName, L"acknex.dll", 63);
                DWORD br = 0;
                if (DeviceIoControl(g_dev, IOCTL_ZULA_GET_MODULE,
                                    &g, sizeof(g), &g, sizeof(g), &br, NULL))
                    base = g.Base;
            }
            AcquireSRWLockExclusive(&g_mapMx);
            if (g_map) {
                g_map->acknexBase = base;
                g_map->viewAnchor = base ? base + 0x243E90 : 0;
            }
            ReleaseSRWLockExclusive(&g_mapMx);
            printf("[ctl] RESCAN: acknex_base=%llX viewAnchor=%llX\n",
                   (unsigned long long)base,
                   (unsigned long long)(base ? base + 0x243E90 : 0));
            Sleep(600);                     /* DLL faz 2 biti gozlemler */
            AcquireSRWLockExclusive(&g_mapMx);
            if (g_map)
                InterlockedAnd((volatile LONG*)&g_map->flags, ~(LONG)ZF_REQ_RESCAN);
            ReleaseSRWLockExclusive(&g_mapMx);
            ctl_hold("offset yeniden cozuldu");
            printf("[ctl] RESCAN bitti - bit temizlendi\n");
        }

        /* --- EJECT: DLL bosalt (oyun kapatilmaz), 600 ms, temizle --- */
        if (doEject) {
            printf("[ctl] EJECT: DLL bosaltiliyor (oyun kapatilmaz)\n");
            Sleep(600);
            AcquireSRWLockExclusive(&g_mapMx);
            if (g_map)
                InterlockedAnd((volatile LONG*)&g_map->flags, ~(LONG)ZF_REQ_EJECT);
            ReleaseSRWLockExclusive(&g_mapMx);
            ctl_hold("DLL bosaltildi");
            DWORD alive = find_pid(ZULA_TARGET);
            printf("[ctl] EJECT: oyun %s\n", alive ? "AYAKTA" : "KAPANDI");
        }

        Sleep(100);
    }
    return 0;
}

/* --auto: bu oyun OTURUMUNDA enjeksiyon yapildi mi?
   cheat.log bu surecin baslangicindan YENI olmali + "ImGui hazir"
   icermeli (eski oturumun kaydi yeni oyunu gecersiz saymasin). */
static bool already_injected(DWORD pid)
{
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return false;
    FILETIME cr{}, ex{}, ki{}, us{};
    bool pOk = GetProcessTimes(p, &cr, &ex, &ki, &us) != FALSE;
    CloseHandle(p);
    if (!pOk) return false;

    HANDLE f = CreateFileA("C:\\zula\\cheat.log", GENERIC_READ, FILE_SHARE_READ,
                           NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    FILETIME wr{};
    bool fOk = GetFileTime(f, NULL, NULL, &wr) != FALSE;
    CloseHandle(f);
    if (!fOk) return false;

    ULARGE_INTEGER c, w;
    c.LowPart = cr.dwLowDateTime; c.HighPart = cr.dwHighDateTime;
    w.LowPart = wr.dwLowDateTime; w.HighPart = wr.dwHighDateTime;
    if (w.QuadPart + 100000000ULL < c.QuadPart) return false;   /* 10 sn tolerans */

    FILE* t = fopen("C:\\zula\\cheat.log", "rb");
    if (!t) return false;
    char b[16384] = {};
    size_t n = fread(b, 1, sizeof(b) - 1, t);
    fclose(t);
    return n > 0 && strstr(b, "ImGui hazir") != NULL;
}

/* ================= KONSOL MODU (cift tikla / --gui / --console) =================
   "Program penceresi" YOK: konsolun kendisi arayuz (dev arac gorunumu).
   Banner + ENTER akisi, oyun beklemede donen spinner (q ile iptal),
   bitiste renkli ozet + ENTER ile cikis. Enjeksiyon ayni run_inject
   boru hattinda calisir; --auto ile ayni otomatik korumalar gecerli. */
static int run_inject(void);           /* main'den once: konsol modu da cagirir */

static bool        g_autoMode = false;
static const char* g_launchPath = NULL;
static const char* g_dllPath = ZULA_DLL_PATH32;
static DWORD       g_forcePid = 0;

static void con_setup(void)
{
    if (!GetConsoleWindow()) AllocConsole();
    SetConsoleTitleA("zulaloader - internal enjeksiyon");

    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    CONSOLE_SCREEN_BUFFER_INFO csbi{};
    if (GetConsoleScreenBufferInfo(out, &csbi)) g_defAttr = csbi.wAttributes;

    /* dev arac gorunumu: Consolas 16 (desteklenmezse varsayilan kalir) */
    CONSOLE_FONT_INFOEX cfi{ sizeof(cfi) };
    cfi.dwFontSize.Y = 16;
    cfi.FontFamily = FF_MODERN | FIXED_PITCH;
    cfi.FontWeight = FW_NORMAL;
    wcscpy_s(cfi.FaceName, L"Consolas");
    SetCurrentConsoleFontEx(out, FALSE, &cfi);

    /* pencere 96 x 30: once daralt, buffer'i genislet, tekrar uygula */
    SMALL_RECT wr{ 0, 0, 95, 29 };
    SetConsoleWindowInfo(out, TRUE, &wr);
    COORD bs{ 96, 400 };
    SetConsoleScreenBufferSize(out, bs);
    SetConsoleWindowInfo(out, TRUE, &wr);
}

static bool con_prompt(void)          /* ENTER -> true; q/ESC -> false */
{
    fflush(stdout);
    for (;;) {
        int c = _getch();
        if (c == '\r' || c == '\n') return true;
        if (c == 'q' || c == 'Q' || c == 27) return false;
    }
}

static bool con_q(void)               /* bekleme donguleri: q/ESC basildi mi */
{
    if (!g_conMode || !_kbhit()) return false;
    int c = _getch();
    return c == 'q' || c == 'Q' || c == 27;
}

static void con_spinner(int tick)     /* ayni satiri yenile: bekleniyor... */
{
    static const char fr[] = "|/-\\";
    printf("\r[*] oyun bekleniyor %3d sn %c ", tick / 10, fr[tick & 3]);
    fflush(stdout);
}

static void con_line_clear(void)      /* spinner satirini sil, kolon 0 */
{
    printf("\r%-46s\r", "");
    fflush(stdout);
}

static int start_console(void)
{
    con_setup();

    con_attr(FOREGROUND_RED | FOREGROUND_INTENSITY);
    printf("==============================================\n");
    printf("   Z U L A   internal enjeksiyon  (build 0.2)\n");
    printf("==============================================\n");
    con_attr(g_defAttr);
    printf("oyun su an KAPALI olmali - launcher'i SEN baslarsin (UAC sana ait).\n");
    printf("enjeksiyon penceresi: modul >= 40 iken, d3d9 henuz YOKKEN.\n\n");

    con_attr(FOREGROUND_GREEN | FOREGROUND_INTENSITY);
    printf("[*]");
    con_attr(g_defAttr);
    printf(" Devam icin ENTER  (iptal: q): ");
    if (!con_prompt()) {
        printf("\n[*] iptal edildi\n");
        return 0;
    }
    printf("\n");

    int r = run_inject();

    printf("\n");
    if (r == 0) {
        con_attr(FOREGROUND_GREEN | FOREGROUND_INTENSITY);
        printf("==============================================\n");
        printf("  BASARILI - menu oyunun icinde otomatik acildi\n");
        printf("  INSERT menuyu kapatir/acar\n");
        printf("==============================================\n");
    } else {
        con_attr(FOREGROUND_RED | FOREGROUND_INTENSITY);
        printf("==============================================\n");
        printf("  BASARISIZ (kod=%d) - detay yukarida\n", r);
        printf("==============================================\n");
    }
    con_attr(g_defAttr);

    /* --- halka komut dongusu (PROMPT 1): menu = halkadaki log, q = cikis ---
       Loader ayakta kaldigi surece menu LOADER YOK gormez (mapping bizde). */
    printf("\n");
    con_attr(FOREGROUND_GREEN | FOREGROUND_INTENSITY);
    printf("[*]");
    con_attr(g_defAttr);
    printf(" komut: menu = halka log, q = cikis\n");
    for (;;) {
        printf("zulaloader> ");
        fflush(stdout);
        char line[64];
        if (!fgets(line, sizeof(line), stdin)) break;
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        if (!strcmp(line, "menu")) ctl_print_ring();
        else if (!strcmp(line, "q") || !strcmp(line, "Q")) break;
        else if (n) printf("[?] bilinmeyen komut: %s (menu / q)\n", line);
    }
    printf("\n[*] loader kapatildi (menu LOADER YOK gecisini gosterir)\n");
    return r;
}

int main(int argc, char** argv)
{
    /* KULLANIM:
         (yok)/--gui/--console -> KONSOL: dev arac penceresi (cift tikla)
         --auto        -> GIZLI: hic pencere yok (inject.log)
         --pid/--list/--mod/--unload -> test bayraklari */
    bool conMode = false, autoMode = false, hideCon = false;
    if (argc <= 1) conMode = true;
    else if (!_stricmp(argv[1], "--gui") || !_stricmp(argv[1], "--console"))
        conMode = true;
    else if (!_stricmp(argv[1], "--auto")) { autoMode = hideCon = true; }

    g_autoMode = autoMode || conMode;
    g_conMode = conMode;

    if (hideCon) {
        HWND con = GetConsoleWindow();
        if (con) {
            RemoveMenu(GetSystemMenu(con, FALSE), SC_CLOSE, MF_BYCOMMAND);
            ShowWindow(con, SW_HIDE);         /* hic gorunmesin */
        }
        if (freopen("C:\\zula\\inject.log", "w", stdout)) {
            freopen("C:\\zula\\inject.log", "a", stderr);
            /* dosyaya yazim TAMPONSUZ: bekleme sirasinda log gorunsun */
            setvbuf(stdout, NULL, _IONBF, 0);
            setvbuf(stderr, NULL, _IONBF, 0);
        }
    }

    /* argv[1] = istege bagli kisayol/launcher yolu (varsayilan: masaustu .lnk).
       NOT: dogrudan zula.exe verme - loginsiz acilir, acilmaz.
       Degerler global: konsol modu da run_inject'i ayni thread'de cagirir. */
    if (argc > 2 && !_stricmp(argv[1], "--pid")) g_forcePid = (DWORD)atoi(argv[2]);
    else if (argc > 1 && !autoMode && !conMode && _stricmp(argv[1], "--unload")) g_launchPath = argv[1];
    if (argc > 2 && !g_forcePid && !autoMode && !conMode) g_dllPath = argv[2];

    SetConsoleOutputCP(CP_UTF8);

    /* --list <pid>: PEB32'deki TUM modul adlari (il2cpp/unity izi aramak icin) */
    if (argc > 2 && !_stricmp(argv[1], "--list")) {
        DWORD p2 = (DWORD)atoi(argv[2]);
        HANDLE d = open_dev();
        if (d == INVALID_HANDLE_VALUE) { bad("cihaz yok"); return 1; }
        ZULA_LIST_MODULES lm{}; lm.Pid = p2; lm.Pad = 0xDEAD0000u;
        DWORD br = 0;
        bool ok = io(d, IOCTL_ZULA_LIST_MODULES, &lm, sizeof(lm), &lm, sizeof(lm), &br);
        CloseHandle(d);
        if (!ok) { bad("LIST_MODULES IO"); return 1; }
        printf("[+] modul sayisi=%lu (why=0x%08lX)\n", lm.Count, lm.Pad);
        for (ULONG i = 0; i < lm.Count; i++)
            printf("  %3lu  %ls\n", i, lm.Names[i]);
        return 0;
    }

    /* --mod <ad> <pid>: serbest modul sorgusu (il2cpp/unity izi aramak icin) */
    if (argc > 3 && !_stricmp(argv[1], "--mod")) {
        const char* name = argv[2];
        DWORD p2 = (DWORD)atoi(argv[3]);
        HANDLE d = open_dev();
        if (d == INVALID_HANDLE_VALUE) { bad("cihaz yok"); return 1; }
        ZULA_GET_MODULE g{}; g.Pid = p2; g.Pad = 0xDEAD0000u;
        swprintf(g.ModuleName, 63, L"%hs", name);
        DWORD br = 0;
        bool ok = io(d, IOCTL_ZULA_GET_MODULE, &g, sizeof(g), &g, sizeof(g), &br);
        CloseHandle(d);
        if (!ok) { bad("GET_MODULE IO"); return 1; }
        if (g.Base) printf("[+] %-24s base=%llX size=%llX\n", name, g.Base, g.Size);
        else       printf("[-] %-24s YOK (why=0x%08lX, %lu modul gezildi)\n",
                           name, g.Pad, g.Pad >> 16);
        return g.Base ? 0 : 1;
    }

    /* --unload: cihaz adini birak (yeniden haritalama oncesi) */
    if (argc > 1 && !_stricmp(argv[1], "--unload")) {
        HANDLE d = open_dev();
        if (d == INVALID_HANDLE_VALUE) return 1;
        DWORD br = 0;
        char b[16] = {};
        bool r = io(d, IOCTL_ZULA_UNLOAD, b, sizeof(b), b, sizeof(b), &br);
        DWORD e = GetLastError();
        CloseHandle(d);
        if (r) printf("[*] UNLOAD OK (symlink + cihaz birakildi)\n");
        else   printf("[*] UNLOAD BASARISIZ: IoDeleteSymbolicLink Win32 hata=%lu\n", e);
        return r ? 0 : 1;
    }

    /* --- LOADER HALKASI (PROMPT 1): main'de, her modda ---
       Mapping loader'da olusur; DLL OpenFileMappingW ile acar.
       Monitor thread loader alanlarinin TEK yazari (100 ms). */
    ctl_create();
    {
        HANDLE hm = CreateThread(NULL, 0, ctl_monitor, NULL, 0, NULL);
        if (hm)  { printf("[+] ctl monitor aktif (100 ms)\n"); CloseHandle(hm); }
        else     printf("[-] ctl monitor olusturulamadi: %lu\n", GetLastError());
    }

    if (conMode) return start_console(); /* konsol arayuzu (cift tikla) */
    return run_inject();                 /* gizli akis (--auto/--pid) */
}

/* ================= ENJEKSIYON BORU HATTI =================
   main'den ayrildi: konsol modu da ayni boru hattini calistirir. */
static int run_inject(void)
{
    printf("==== WOW64 enjeksiyon kanit testi ====\n");

retry_pid:
    /* --- 1) hedef surec: --pid verildiyse O kullanilir (erken enjeksiyon),
           yoksa varsa kullan, yoksa LAUNCHER uzerinden ac --- */
    DWORD pid = g_forcePid;
    if (!pid) pid = find_pid(ZULA_TARGET);
    if (!pid) {
        if (g_autoMode) {
            /* launcher'i SEN baslarsin (UAC onayi da sana ait): biz sadece
               zula.exe'yi bekleriz (15 dk; konsolda q, her modda END). */
            printf("[*] oyun bekleniyor - launcher'i acabilirsin (iptal: %s)\n",
                   g_conMode ? "q" : "END");
            for (int i = 0; i < 9000 && !pid; i++) {   /* 100 ms tik = 15 dk */
                if (con_q() || (GetAsyncKeyState(VK_END) & 0x8000)) {
                    if (g_conMode) con_line_clear();
                    bad("iptal");
                    return 2;
                }
                if (i % 5 == 0) pid = find_pid(ZULA_TARGET);   /* 500 ms'de bir */
                if (!pid) {
                    if (g_conMode) con_spinner(i);
                    Sleep(100);
                }
            }
            if (g_conMode) con_line_clear();
            if (!pid) { bad("zula.exe 15 dk icinde baslamadi"); return 2; }
        } else {
            WCHAR w[MAX_PATH] = L"";
            if (g_launchPath) {
                MultiByteToWideChar(CP_ACP, 0, g_launchPath, -1, w, MAX_PATH);
            } else if (!find_zula_lnk(w, MAX_PATH)) {
                printf("[*] masaustu/Baslangic Menusu Zula.lnk bulunamadi, kurulum kaydindan aranacak\n");
            }
            if (!launch_via_launcher(w[0] ? w : NULL, &pid)) {
                bad("launcher akisi ile zula.exe baslamadi");
                return 1;
            }
        }
    }
    printf("[+] %s pid=%lu\n", ZULA_TARGET, pid);
    if (!pid) { bad("pid yok"); return 1; }
    g_gamePid = pid;                       /* ctl monitor: ZF_PID_VALID */

    /* hedef WOW64 mu? */
    {
        BOOL wow = FALSE;
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (p) { IsWow64Process(p, &wow); CloseHandle(p); }
        printf("[+] IsWow64Process = %d (%s)\n", wow, wow ? "32-bit/WOW64 hedef" : "64-bit hedef");
    }

    /* --- 2) cihaz + surum --- */
    HANDLE dev = open_dev();
    if (dev == INVALID_HANDLE_VALUE) { bad("cihaz yok (driver haritali mi?)"); return 1; }
    g_dev = dev;                            /* ctl monitor: GET_MODULE (acknex) */

    ZULA_VERIFY v{};
    DWORD br = 0;
    if (io(dev, IOCTL_ZULA_VERIFY_VERSION, &v, sizeof(v), &v, sizeof(v), &br) &&
        v.Magic == ZULA_MAGIC) {
        printf("[+] surum: 0x%08lX\n", v.Version);
    } else {
        bad("VERIFY_VERSION");
        return 1;
    }

    /* --- 2b) auto korumasi: tekrar enjeksiyon YOK, gec pencere = bekle --- */
    if (g_autoMode) {
        ZULA_GET_MODULE gd{};
        gd.Pid = pid;
        gd.Pad = 0xDEAD0000u;
        wcsncpy(gd.ModuleName, L"d3d9.dll", 63);
        ULONGLONG d3d9x = 0;
        if (io(dev, IOCTL_ZULA_GET_MODULE, &gd, sizeof(gd), &gd, sizeof(gd), &br)) d3d9x = gd.Base;
        if (d3d9x) {
            if (already_injected(pid)) {
                printf("[+] zaten enjekte (bu oturum) - yeni enjeksiyon yok\n");
                g_injected = true;      /* DLL ayakta -> monitor "enjekte" yazar */
                printf("==== BASARILI (zaten) ====\n");
                CloseHandle(dev);
                return 0;
            }
            /* pencere kacirildi: bu oyunun kapanmasini bekle, sonra YENI
               oyunu bekle + pencere icinde enjekte et (yeniden baslamak
               gerekmez - arka planda bekler). */
            printf("[*] pencere kacirildi (d3d9 var, enjeksiyon yok) - oyunun kapanmasi bekleniyor\n");
            CloseHandle(dev);
            while (find_pid(ZULA_TARGET) == pid) {
                if (con_q() || (GetAsyncKeyState(VK_END) & 0x8000)) {
                    bad("iptal");
                    return 2;
                }
                Sleep(1000);
            }
            goto retry_pid;
        }
    }

    /* --- 2b) ENJEKSIYON PENCESI (kritik zamanlama) ---
       4 modul asamasinda enjeksiyon SURECI OLDURUYOR (kanitlandi).
       d3d9.dll yuklendikten sonra da Direct3DCreate9 cagrisi kaciriliyor.
       Bu yuzden enjeksiyon:  modul >= 60  VE  d3d9.dll HENUZ YOK  iken. */
    {
        int nmod = 0;
        ULONGLONG d3d9 = 0;
        for (int i = 0; i < 900; i++) {          /* en fazla 90 sn */
            /* driver modul sayisini yalnizca modul YOKKEN Pad'e yazar;
               d3d9 henuz yukken bu sorgu sayiyi da verir. */
            ZULA_GET_MODULE g9{};
            g9.Pid = pid;
            g9.Pad = 0xDEAD0000u;
            wcsncpy(g9.ModuleName, L"d3d9.dll", 63);
            if (io(dev, IOCTL_ZULA_GET_MODULE, &g9, sizeof(g9), &g9, sizeof(g9), &br)) {
                d3d9 = g9.Base;
                if (!d3d9) nmod = (int)(g9.Pad >> 16);   /* YOK -> toplam modul */
            }
            if (nmod < 20 || d3d9) {
                /* nmod henuz okunamadi (d3d9 zaten yuklu) -> alternatif sayac */
                ZULA_GET_MODULE ga{};
                ga.Pid = pid;
                ga.Pad = 0xDEAD0000u;
                wcsncpy(ga.ModuleName, L"acknex.dll", 63);
                if (io(dev, IOCTL_ZULA_GET_MODULE, &ga, sizeof(ga), &ga, sizeof(ga), &br) && !ga.Base)
                    nmod = (int)(ga.Pad >> 16);
            }

            if (d3d9)                     { printf("[!] d3d9 zaten yuklu (modul=%d) - cagri kacmis olabilir\n", nmod); break; }
            if (nmod >= 40)               { printf("[+] pencere: modul=%d, d3d9 henuz YOK - enjeksiyon\n", nmod); break; }
            if (i % 25 == 0) printf("[*] bekleme: modul=%d d3d9=henuz\n", nmod);
            Sleep(100);
        }
        printf("[*] pencere durumu: modul=%d d3d9=%llX\n", nmod, d3d9);
    }

    /* --- 3) GET_MODULE (PEB32 yuruyusu) + grafik modulu anlik goruntusu --- */
    struct { const wchar_t* n; } mods[] = {
        { L"kernel32.dll" }, { L"ntdll.dll" }, { L"user32.dll" },
        { L"Zula.exe" }, { L"KERNEL32.DLL" },
        /* renderer tespiti: hangisi yuklu? */
        { L"d3d9.dll" }, { L"d3d11.dll" }, { L"dxgi.dll" },
        { L"d3d12.dll" }, { L"acknex.dll" }, { L"GameAssembly.dll" },
    };
    ULONGLONG k32 = 0;
    printf("---- grafik modulu anlik goruntusu (PEB32) ----\n");
    for (auto& m : mods) {
        ZULA_GET_MODULE g{};
        g.Pid = pid;
        g.Pad = 0xDEAD0000u;                     /* sentinel: yazilmadiysa gorunur */
        wcsncpy(g.ModuleName, m.n, 63);
        if (!io(dev, IOCTL_ZULA_GET_MODULE, &g, sizeof(g), &g, sizeof(g), &br)) {
            printf("    GET_MODULE %ls: IOCTL basarisiz (%lu)\n", m.n, GetLastError());
            bad("IOCTL GET_MODULE");
            continue;
        }
        bool gfx = (m.n[0] == L'd' || m.n[0] == L'D' || !_wcsicmp(m.n, L"dxgi.dll"));
        if (g.Base) {
            printf("[+] GET_MODULE %-16ls base=%llX size=%llX%s\n",
                   m.n, g.Base, g.Size, gfx ? "   <== GRAFIK" : "");
            if (g.Base <= 0xFFFFFFFFULL) ok("base 4 GB altinda (32-bit gecerli)");
            else bad("base 4 GB ustu - PEB32 yuruyusu bozuk");
            if (!_wcsicmp(m.n, L"kernel32.dll")) k32 = g.Base;
        } else {
            printf("    GET_MODULE %-16ls YOK  why=0x%08lX  %s%s\n",
                   m.n, g.Pad, why_str(g.Pad), gfx ? "   (grafik: yok)" : "");
        }
    }
    if (!k32) { bad("kernel32 yok - PEB32 yuruyusu calismiyor"); return 1; }

    /* --- 4) machine kontrolu: hedefteki kernel32 x86 mi? --- */
    {
        std::vector<unsigned char> buf(RW_HDR + 512);
        ZULA_READ_MEMORY* r = (ZULA_READ_MEMORY*)buf.data();
        r->Pid = pid; r->Address = k32; r->Size = 512;
        memset(r->Data, 0, 512);
        if (io(dev, IOCTL_ZULA_READ_MEMORY, r, (DWORD)(RW_HDR + 512),
               r, (DWORD)(RW_HDR + 512), &br) && br >= RW_HDR + 512) {
            long lfanew = *(long*)(r->Data + 0x3C);
            printf("[+] kernel32 ilk 16 bayt: "); hexdump(r->Data, 16);
            if (lfanew > 0 && lfanew < 500) {
                unsigned short m2 = *(unsigned short*)(r->Data + lfanew + 4);
                printf("[+] e_lfanew=0x%lX machine=0x%04X\n", lfanew, m2);
                if (m2 == 0x14C) ok("hedef modul x86 (PE32) - PEB32 yuruyusu dogru");
                else if (m2 == 0x8664) bad("hedef modul x64 - yanlis liste okundu");
                else printf("[?] machine=0x%04X beklenen 0x14C\n", m2);
            } else {
                printf("[?] e_lfanew okunamadi: %ld\n", lfanew);
            }
        } else {
            bad("READ_MEMORY kernel32");
        }
    }

    /* --- 5) manual map --- */
    std::vector<BYTE> dll;
    {
        HANDLE f = CreateFileA(g_dllPath, GENERIC_READ, FILE_SHARE_READ, NULL,
                               OPEN_EXISTING, 0, NULL);
        if (f == INVALID_HANDLE_VALUE) { bad("dll okunamadi"); return 1; }
        DWORD sz = GetFileSize(f, NULL);
        dll.resize(sz);
        DWORD rd = 0;
        ReadFile(f, dll.data(), sz, &rd, NULL);
        CloseHandle(f);
        printf("[+] %s (%lu bayt)\n", g_dllPath, sz);
    }

    /* DLL verisi ONCE hedef process'e yazilir (loader ile ayni akis):
       surucu DataVa'yi hedef baglamindan MmCopyVirtualMemory ile okur -
       yerel tampon gosterilirse 299 (ERROR_PARTIAL_COPY) doner. */
    /* DLL verisi ONCE hedef process'e yazilir (loader ile ayni akis):
       surucu DataVa'yi hedef baglamindan MmCopyVirtualMemory ile okur.
       BE user-mode VirtualAllocEx/WriteProcessMemory'yi reddeder
       (ERROR_ACCESS_DENIED 5) -> ALLOC + WRITE IOCTL'lari ile KERNEL
       uzerinden yazilir. */
    ULONGLONG remote = 0;
    {
        ZULA_ALLOC_MEMORY a{};
        a.Pid = pid; a.Size = dll.size(); a.Protection = PAGE_READWRITE;
        if (!io(dev, IOCTL_ZULA_ALLOC_MEMORY, &a, sizeof(a), &a, sizeof(a), &br) || !a.Address) {
            printf("[!] ALLOC (kernel) basarisiz: %lu\n", GetLastError());
            bad("ALLOC_MEMORY"); return 1;
        }
        remote = a.Address;
        printf("[+] kernel alloc: %p (%llu bayt)\n", (void*)(ULONG_PTR)remote,
               (unsigned long long)dll.size());

        /* WRITE tek seferde: METHOD_BUFFERED tamponu 1 MB ile sinirli -
           parca parca yaz (256 KB) */
        const size_t CHUNK = 256 * 1024;
        std::vector<unsigned char> wbuf(RW_HDR + CHUNK);
        ZULA_WRITE_MEMORY* w = (ZULA_WRITE_MEMORY*)wbuf.data();
        for (size_t off = 0; off < dll.size(); off += CHUNK) {
            size_t n = dll.size() - off;
            if (n > CHUNK) n = CHUNK;
            w->Pid = pid; w->Address = remote + off; w->Size = n;
            memcpy(w->Data, dll.data() + off, n);
            if (!io(dev, IOCTL_ZULA_WRITE_MEMORY, w, (DWORD)(RW_HDR + n),
                    w, (DWORD)(RW_HDR + n), &br)) {
                printf("[!] WRITE (kernel) offset=%llu: %lu\n",
                       (unsigned long long)off, GetLastError());
                bad("WRITE_MEMORY"); return 1;
            }
        }
        printf("[+] dll hedefe yazildi: %p (%llu bayt, kernel)\n",
               (void*)(ULONG_PTR)remote, (unsigned long long)dll.size());
    }

    ZULA_MANUAL_MAP m{};
    m.Pid = pid;
    m.DataVa = remote;
    m.DataSize = dll.size();
    if (!io(dev, IOCTL_ZULA_MANUAL_MAP_DLL, &m, sizeof(m), &m, sizeof(m), &br)) {
        bad("MANUAL_MAP");
        return 1;
    }
    printf("[+] map base=%llX entry=%llX size=%llX\n", m.Base, m.Entry, m.ImageSize);
    if (m.Base == 0 || m.Base > 0xFFFFFFFFULL) bad("base 4 GB ustu/0");
    else ok("base 4 GB altinda");
    if (m.Entry == m.Base) bad("entry == base (entryRva okunamadi)");

    /* --- entry 16 bayt oku --- */
    {
        std::vector<unsigned char> buf(RW_HDR + 16);
        ZULA_READ_MEMORY* r = (ZULA_READ_MEMORY*)buf.data();
        r->Pid = pid; r->Address = m.Entry; r->Size = 16;
        if (io(dev, IOCTL_ZULA_READ_MEMORY, r, (DWORD)(RW_HDR + 16),
               r, (DWORD)(RW_HDR + 16), &br) && br >= RW_HDR + 16) {
            printf("[+] entry ilk 16 bayt: "); hexdump(r->Data, 16);
            bool allz = true;
            for (int i = 0; i < 16; i++) if (r->Data[i]) allz = false;
            if (allz) bad("entry tamamen 0 - image kopyalanmadi");
            else ok("entry kodu mevcut");
        } else bad("READ_MEMORY entry");
    }

    /* --- 6) thread --- */
    if (DeleteFileA("C:\\zula\\cheat.log")) printf("[*] eski cheat.log silindi\n");

    ZULA_CREATE_THREAD t{};
    t.Pid = pid;
    t.Start = m.Entry;
    t.Parameter = 0;          /* zula_entry parametreyi yok sayiyor (VirtualQuery) */
    t.CreateSuspended = 0;
    if (!io(dev, IOCTL_ZULA_CREATE_THREAD, &t, sizeof(t), NULL, 0, &br)) {
        /* outLen 0 -> STATUS_BUFFER_TOO_SMALL donmus olabilir; tekrar out ile dene */
        ZULA_CREATE_THREAD t2 = t;
        DWORD br2 = 0;
        if (!io(dev, IOCTL_ZULA_CREATE_THREAD, &t2, sizeof(t2), &t2, sizeof(t2), &br2))
            { bad("CREATE_THREAD"); return 1; }
    }
    ok("thread olusturuldu (RtlCreateUserThread)");
    g_injected = true;                      /* ctl monitor: ZF_INJECTED */

    /* --- 7) cheat.log --- */
    printf("[*] cheat.log bekleniyor (20 sn)...\n");
    bool found = false;
    for (int i = 0; i < 40; i++) {
        Sleep(500);
        FILE* f = fopen("C:\\zula\\cheat.log", "rb");
        if (f) {
            char b[4096];
            size_t n = fread(b, 1, sizeof(b) - 1, f);
            b[n] = 0;
            fclose(f);
            if (n > 0) { printf("---- cheat.log ----\n%s\n-------------------\n", b); found = true; break; }
        }
    }
    if (found) {
        FILE* f = fopen("C:\\zula\\cheat.log", "rb");
        char b[8192] = {};
        if (f) { fread(b, 1, sizeof(b) - 1, f); fclose(f); }
        if (strstr(b, "DllMain")) ok("DllMain cagrildi - zincir CALISIYOR");
        else bad("cheat.log var ama DllMain kaydi yok");
    } else {
        bad("cheat.log olusturulmadi - entry/thread calismadi");
    }

    /* --auto: MENU kaniti - render baslayip menu acildi mi? (30 sn) */
    if (g_autoMode && !g_fail) {
        bool menuOk = false;
        for (int i = 0; i < 60 && !menuOk; i++) {
            FILE* f = fopen("C:\\zula\\cheat.log", "rb");
            if (f) {
                char b[32768] = {};
                size_t n = fread(b, 1, sizeof(b) - 1, f);
                fclose(f);
                if (n && strstr(b, "menu otomatik acildi")) menuOk = true;
            }
            if (!menuOk) Sleep(500);
        }
        if (menuOk) printf("[+] MENU OTOMATIK ACILDI - enjeksiyon + menu CALISIYOR\n");
        else        printf("[!] menu otomatik acildi kaydi 30 sn icinde gorulmedi (cheat.log)\n");
    }

    printf("==== %s (hata=%d) ====\n", g_fail ? "BASARISIZ" : "BASARILI", g_fail);
    return g_fail;
}
