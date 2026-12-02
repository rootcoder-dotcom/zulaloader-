#include <Windows.h>
#include <tlhelp32.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <vector>
#include <string>
#include <cstdio>
#include <cstring>
#include "shared.h"

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "uuid.lib")

static HANDLE g_dev = INVALID_HANDLE_VALUE;
static SC_HANDLE g_scm = NULL;
static SC_HANDLE g_svc = NULL;

static void log(const char* fmt, ...)
{
    SYSTEMTIME t;
    va_list a;
    GetLocalTime(&t);
    printf("%02d:%02d:%02d: ", t.wHour, t.wMinute, t.wSecond);
    va_start(a, fmt);
    vprintf(fmt, a);
    va_end(a);
    printf("\n");
    // cikti dosyaya/pipe'a yonlendirildiginde tamponlanir; aninda gorunsun diye flush
    fflush(stdout);
}

static bool privilege(LPCWSTR name)
{
    HANDLE tok;
    TOKEN_PRIVILEGES tp;
    LUID luid;
    bool ok = false;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) return false;
    if (LookupPrivilegeValueW(NULL, name, &luid)) {
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        ok = AdjustTokenPrivileges(tok, FALSE, &tp, sizeof(tp), NULL, NULL) != 0;
    }
    CloseHandle(tok);
    return ok;
}

// Eski servis kaydi silinmeyi bekliyorsa (1072) veya yol farki varsa
// kayit yok olana kadar bekleyip yeniden olusturur.
static bool create_service_retry()
{
    for (int i = 0; i < 60; i++) {
        g_svc = CreateServiceW(g_scm, ZULA_SERVICE_NAME, ZULA_SERVICE_NAME,
                               SERVICE_ALL_ACCESS, SERVICE_KERNEL_DRIVER, SERVICE_DEMAND_START,
                               SERVICE_ERROR_IGNORE, L"C:\\zula\\zuladrv.sys", NULL, NULL, NULL, NULL, NULL);
        if (g_svc) return true;

        DWORD e = GetLastError();
        if (e == ERROR_SERVICE_EXISTS) {
            g_svc = OpenServiceW(g_scm, ZULA_SERVICE_NAME, SERVICE_ALL_ACCESS);
            if (!g_svc) { log("[-] Servis acilamadi: %lu", GetLastError()); return false; }

            // binPath C:\zula degilse duzelt (eski build\ yolu kalmis olabilir)
            // ChangeServiceConfigW 11 parametre alir: son ikisi ServiceStartName, Password, DisplayName
            if (!ChangeServiceConfigW(g_svc, SERVICE_KERNEL_DRIVER, SERVICE_DEMAND_START,
                                      SERVICE_ERROR_IGNORE, L"C:\\zula\\zuladrv.sys",
                                      NULL, NULL, NULL, NULL, NULL, NULL)) {
                DWORD ce = GetLastError();
                if (ce != ERROR_SERVICE_MARKED_FOR_DELETE) {
                    log("[!] Servis yolu degistirilemedi: %lu", ce);
                    return true;
                }
                CloseServiceHandle(g_svc);
                g_svc = NULL;
            } else {
                log("[+] Servis yolu guncellendi: C:\\zula\\zuladrv.sys");
                return true;
            }
        } else if (e != ERROR_SERVICE_MARKED_FOR_DELETE) {
            log("[-] Servis olusturulamadi: %lu", e);
            return false;
        }

        // 1072: silinmeyi bekleyen eski kayit - kisa bekleme ile tekrar dene
        if ((i % 4) == 0) log("[!] Servis silinmeyi bekliyor, tekrar deneniyor... (%d/60)", i / 4 + 1);
        Sleep(500);
    }
    log("[-] Servis kaydi hala silinmedi (1072) - acik handle tutuyor olabilir");
    return false;
}

static bool install()
{
    g_scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    if (!g_scm) { log("[-] SCM acilamadi: %lu", GetLastError()); return false; }

    if (!create_service_retry()) return false;

    if (!StartServiceW(g_svc, 0, NULL)) {
        DWORD e = GetLastError();
        if (e != ERROR_SERVICE_ALREADY_RUNNING) { log("[-] Surucu baslatilamadi: %lu", e); return false; }
    }

    for (int i = 0; i < 50; i++) {
        SERVICE_STATUS st;
        if (QueryServiceStatus(g_svc, &st) && st.dwCurrentState == SERVICE_RUNNING) return true;
        Sleep(100);
    }
    log("[-] Surucu RUNNING durumuna gecmedi");
    return false;
}

static bool connect()
{
    g_dev = CreateFileA(ZULA_WIN32_NAME, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (g_dev == INVALID_HANDLE_VALUE)
        g_dev = CreateFileA(ZULA_GLOBAL_NAME, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (g_dev == INVALID_HANDLE_VALUE) { log("[-] Cihaz acilamadi: %lu", GetLastError()); return false; }

    ZULA_VERIFY v{};
    DWORD ret = 0;
    if (!DeviceIoControl(g_dev, IOCTL_ZULA_VERIFY_VERSION, NULL, 0, &v, sizeof(v), &ret, NULL)) {
        log("[-] Surucu dogrulanamadi: %lu", GetLastError());
        return false;
    }
    if (v.Magic != ZULA_MAGIC || v.Version < ZULA_DRIVER_VERSION) {
        log("[-] Surucu surumu uyumsuz (0x%08X)", v.Version);
        return false;
    }
    return true;
}

static bool read_mem(DWORD pid, ULONGLONG addr, void* dst, ULONG size)
{
    std::vector<BYTE> buf(sizeof(ZULA_READ_MEMORY) + size);
    auto* r = (ZULA_READ_MEMORY*)buf.data();
    DWORD ret = 0;

    r->Pid = pid;
    r->Address = addr;
    r->Size = size;

    if (!DeviceIoControl(g_dev, IOCTL_ZULA_READ_MEMORY, buf.data(), sizeof(ZULA_READ_MEMORY),
                         buf.data(), (DWORD)buf.size(), &ret, NULL))
        return false;

    memcpy(dst, r->Data, size);
    return true;
}

static bool write_mem(DWORD pid, ULONGLONG addr, const void* src, ULONG size)
{
    std::vector<BYTE> buf(sizeof(ZULA_WRITE_MEMORY) + size);
    auto* w = (ZULA_WRITE_MEMORY*)buf.data();
    DWORD ret = 0;

    w->Pid = pid;
    w->Address = addr;
    w->Size = size;
    memcpy(w->Data, src, size);

    return DeviceIoControl(g_dev, IOCTL_ZULA_WRITE_MEMORY, buf.data(), (DWORD)buf.size(),
                           NULL, 0, &ret, NULL) != 0;
}

static DWORD find_pid(const char* name)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32 pe{ sizeof(pe) };
    DWORD pid = 0;

    if (snap == INVALID_HANDLE_VALUE) return 0;
    if (Process32First(snap, &pe)) {
        do {
            if (!_stricmp(pe.szExeFile, name)) { pid = pe.th32ProcessID; break; }
        } while (Process32Next(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

static bool load_file(const char* path, std::vector<BYTE>& out)
{
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0) { fclose(f); return false; }
    out.resize((size_t)n);
    bool ok = fread(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    return ok;
}

/* ---- hazirlik kapisi: gercek oyun hazir mi? ---- */

struct WndFind { DWORD pid; bool found; };

static BOOL CALLBACK wnd_cb(HWND h, LPARAM l)
{
    auto* p = (WndFind*)l;
    DWORD o = 0;
    GetWindowThreadProcessId(h, &o);
    if (o == p->pid && IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) {
        p->found = true;
        return FALSE;
    }
    return TRUE;
}

// oyun gercekten hazir mi: GameAssembly + ana pencere + BE servisi
// (why: hangi asama eksik, bekleme log'u icin)
static bool game_up(DWORD pid, const char** why)
{
    if (why) *why = NULL;

    bool ga = false;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (s == INVALID_HANDLE_VALUE) {
        if (why) *why = "modul listesi okunamadi (admin gerekebilir)";
        return false;
    }
    MODULEENTRY32 me{ sizeof(me) };
    if (Module32First(s, &me)) do {
        if (!_stricmp(me.szModule, "GameAssembly.dll")) { ga = true; break; }
    } while (Module32Next(s, &me));
    CloseHandle(s);
    if (!ga) {
        if (why) *why = "GameAssembly.dll yuklenmedi";
        return false;
    }

    WndFind w{ pid, false };
    EnumWindows(wnd_cb, (LPARAM)&w);
    if (!w.found) {
        if (why) *why = "oyun penceresi acilmadi";
        return false;
    }

    /* BE servisi: var ama calismiyorsa bekle; yoksa yumusak gecis */
    SC_HANDLE m = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (m) {
        SC_HANDLE b = OpenServiceW(m, L"BEService", SERVICE_QUERY_STATUS);
        if (b) {
            SERVICE_STATUS st;
            bool run = QueryServiceStatus(b, &st) && st.dwCurrentState == SERVICE_RUNNING;
            CloseServiceHandle(b);
            CloseServiceHandle(m);
            if (!run) {
                if (why) *why = "BEService calismiyor";
                return false;
            }
        } else CloseServiceHandle(m);
    }
    return true;
}

// ayni addaki tum surecleri dolas; kapiden gecen ilk gercek oyunu dondur
static DWORD wait_game()
{
    const char* why = NULL;
    for (int i = 0; i < 1200; i++) {          // 10 dk
        DWORD found = 0;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32 pe{ sizeof(pe) };
            if (Process32First(snap, &pe)) {
                do {
                    if (!_stricmp(pe.szExeFile, ZULA_TARGET) &&
                        game_up(pe.th32ProcessID, &why)) {
                        found = pe.th32ProcessID;
                        break;
                    }
                } while (Process32Next(snap, &pe));
            }
            CloseHandle(snap);
        }
        if (found) return found;
        if (GetAsyncKeyState(VK_END) & 0x8000) return 0;   // iptal
        if (why && (i % 60) == 0) log("[*] bekleniyor: %s", why);
        Sleep(500);
    }
    return 0;
}

/* ---- launcher akisi ---- */

// kucuk harfe cevir / icerik ara (DisplayName "Zula" icermeli)
static WCHAR lowc(WCHAR c) { return (c >= L'A' && c <= L'Z') ? (WCHAR)(c + 32) : c; }

static bool wcontains(const WCHAR* hay, const WCHAR* needle)
{
    for (const WCHAR* p = hay; *p; p++) {
        const WCHAR* a = p;
        const WCHAR* b = needle;
        while (*a && *b && lowc(*a) == lowc(*b)) { a++; b++; }
        if (!*b) return true;
    }
    return false;
}

static bool find_lnk(WCHAR* out, DWORD cch)
{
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

// Kisayol yoksa: Uninstall kaydindaki InstallLocation (yedek yol)
static bool find_install_dir(WCHAR* out, DWORD cch)
{
    static const WCHAR* keys[2] = {
        L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\",
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
    };

    for (int k = 0; k < 2; k++) {
        HKEY h = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, keys[k], 0, KEY_READ, &h) != ERROR_SUCCESS)
            continue;

        bool found = false;
        for (DWORD idx = 0; !found; idx++) {
            WCHAR sub[256];
            DWORD slen = 256;
            if (RegEnumKeyExW(h, idx, sub, &slen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;

            HKEY s = NULL;
            if (RegOpenKeyExW(h, sub, 0, KEY_READ, &s) != ERROR_SUCCESS) continue;

            WCHAR disp[256];
            DWORD type = 0, sz = sizeof(disp);
            if (RegQueryValueExW(s, L"DisplayName", NULL, &type, (LPBYTE)disp, &sz) == ERROR_SUCCESS &&
                (type == REG_SZ || type == REG_EXPAND_SZ) && wcontains(disp, L"Zula")) {
                WCHAR loc[MAX_PATH];
                sz = sizeof(loc);
                type = 0;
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

static bool launch_launcher()
{
    WCHAR lnk[MAX_PATH];
    WCHAR exe[MAX_PATH] = L"";
    WCHAR dir[MAX_PATH] = L"";
    WCHAR target[MAX_PATH] = L"";
    const WCHAR* file = NULL;

    if (find_lnk(lnk, MAX_PATH)) {
        file = lnk;

        // hedefi coz: sadece dogrulama ve log icin (basarisiz olsa da devam)
        CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
        IShellLinkW* sl = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                       IID_IShellLinkW, (void**)&sl))) {
            IPersistFile* pf = nullptr;
            if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) {
                if (SUCCEEDED(pf->Load(lnk, STGM_READ))) {
                    sl->GetPath(target, MAX_PATH, NULL, SLGP_RAWPATH);
                    sl->GetWorkingDirectory(dir, MAX_PATH);
                }
                pf->Release();
            }
            sl->Release();
        }
        CoUninitialize();
    } else {
        WCHAR inst[MAX_PATH];
        if (find_install_dir(inst, MAX_PATH) &&
            (find_exe_in(inst, L"*launcher*.exe", exe, MAX_PATH) ||
             find_exe_in(inst, L"Zula*.exe", exe, MAX_PATH))) {
            file = exe;
            wcscpy_s(target, MAX_PATH, exe);
            wcscpy_s(dir, MAX_PATH, inst);
        }
    }

    if (!file) { log("[-] Zula kisayolu/kurulumu bulunamadi"); return false; }

    log("[+] hedef: %ls", target[0] ? target : L"(cozulemedi)");

    SHELLEXECUTEINFOW si{ sizeof(si) };
    si.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    si.lpVerb = L"open";
    si.lpFile = file;                                 // once .lnk, yoksa launcher exe
    si.lpDirectory = dir[0] ? dir : NULL;
    si.nShow = SW_SHOWNORMAL;

    if (!ShellExecuteExW(&si)) { log("[-] launcher baslatilamadi: %lu", GetLastError()); return false; }
    if (si.hProcess) CloseHandle(si.hProcess);
    return true;
}

/* hedef WOW64 (32-bit) ise cheat32, 64-bit ise cheat64 gonder */
static const char* dll_path_for(DWORD pid)
{
    BOOL wow = FALSE;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (p) {
        IsWow64Process(p, &wow);
        CloseHandle(p);
    } else {
        log("[!] mimari okunamadi (%lu), x86 varsayildi", GetLastError());
        wow = TRUE;                      /* zula.exe x86 (WOW64) */
    }
    return wow ? ZULA_DLL_PATH32 : ZULA_DLL_PATH64;
}

static bool inject(DWORD pid)
{
    std::vector<BYTE> dll;
    ULONGLONG remote = 0;
    DWORD ret = 0;

    const char* dllPath = dll_path_for(pid);
    log("[+] DLL: %s", dllPath);
    if (!load_file(dllPath, dll)) { log("[-] %s okunamadi", dllPath); return false; }

    ZULA_ALLOC_MEMORY alloc{};
    alloc.Pid = pid;
    alloc.Size = dll.size();
    alloc.Protection = PAGE_READWRITE;

    if (!DeviceIoControl(g_dev, IOCTL_ZULA_ALLOC_MEMORY, &alloc, sizeof(alloc), &alloc, sizeof(alloc), &ret, NULL)) {
        log("[-] Bellek ayrilamadi: %lu", GetLastError());
        return false;
    }
    remote = alloc.Address;

    if (!write_mem(pid, remote, dll.data(), (ULONG)dll.size())) {
        log("[-] DLL yazilamadi: %lu", GetLastError());
        return false;
    }

    ZULA_MANUAL_MAP map{};
    map.Pid = pid;
    map.DataVa = remote;
    map.DataSize = dll.size();

    if (!DeviceIoControl(g_dev, IOCTL_ZULA_MANUAL_MAP_DLL, &map, sizeof(map), &map, sizeof(map), &ret, NULL)) {
        log("[-] Manual map basarisiz: %lu", GetLastError());
        return false;
    }

    ZULA_CREATE_THREAD thr{};
    thr.Pid = pid;
    thr.Start = map.Entry;
    thr.Parameter = map.Base;
    thr.CreateSuspended = 0;

    if (!DeviceIoControl(g_dev, IOCTL_ZULA_CREATE_THREAD, &thr, sizeof(thr), NULL, 0, &ret, NULL)) {
        log("[-] Thread olusturulamadi: %lu", GetLastError());
        return false;
    }

    log("[+] Map edildi: base 0x%llX, entry 0x%llX, boyut 0x%llX",
        map.Base, map.Entry, map.ImageSize);
    return true;
}

/* ================= EXTERNAL: overlay sureci (REPL inject/eject) =================
   external mimaride "inject" = oyuna DLL girmek DEGIL; ayri surec olan
   overlay.exe'yi pid ile baslatmaktir. Oyunda kod yok, cokme yok. */
static DWORD g_ovPid = 0;

static const char* overlay_path()
{
    static const char* cand[] = { "C:\\zula\\overlay.exe", "build\\overlay.exe" };
    for (auto c : cand) {
        DWORD a = GetFileAttributesA(c);
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) return c;
    }
    return cand[0];
}

static bool overlay_alive()
{
    if (!g_ovPid) return false;
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, g_ovPid);
    if (!h) { g_ovPid = 0; return false; }
    bool run = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    if (!run) g_ovPid = 0;
    return run;
}

static bool overlay_start(DWORD pid)
{
    if (overlay_alive()) { log("[!] overlay zaten acik (pid %lu)", g_ovPid); return true; }
    const char* exe = overlay_path();
    char cmd[260];
    snprintf(cmd, sizeof(cmd), "\"%s\" --pid %lu", exe, pid);

    STARTUPINFOA si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        log("[-] overlay baslatilamadi (%s): %lu", exe, GetLastError());
        return false;
    }
    g_ovPid = pi.dwProcessId;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    log("[+] overlay: %s (pid %lu, hedef %lu)", exe, g_ovPid, pid);
    return true;
}

static void overlay_stop()
{
    if (!g_ovPid) { log("[-] overlay kapali"); return; }
    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, g_ovPid);
    if (h) { TerminateProcess(h, 0); CloseHandle(h); }
    log("[+] overlay kapatildi (pid %lu)", g_ovPid);
    g_ovPid = 0;
}

/* GET_MODULE: acknex.dll tabani (dis surecten) */
static ULONGLONG module_base(DWORD pid, const char* name)
{
    if (g_dev == INVALID_HANDLE_VALUE) return 0;
    ZULA_GET_MODULE g{};
    g.Pid = pid;
    g.Pad = 0xDEAD0000u;
    swprintf(g.ModuleName, 63, L"%hs", name);
    DWORD ret = 0;
    if (!DeviceIoControl(g_dev, IOCTL_ZULA_GET_MODULE, &g, sizeof(g), &g, sizeof(g), &ret, NULL))
        return 0;
    return g.Base;
}

/* offsets.ini sayimi: "scan" ve "status" icin */
static int offs_count(int* verOk)
{
    if (verOk) *verOk = 0;
    FILE* f = fopen("C:\\zula\\offsets.ini", "r");
    if (!f) return 0;
    char line[256];
    int n = 0, first = 1, ver = 0;
    while (fgets(line, sizeof(line), f)) {
        if (first) {
            first = 0;
            if (!strncmp(line, "ver=", 4) || !strncmp(line, "acknex_ver=", 11)) ver = 1;
            continue;
        }
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        if (strchr(line, '=')) n++;
    }
    fclose(f);
    if (verOk) *verOk = ver;
    return n;
}

static void teardown()
{
    if (g_ovPid) overlay_stop();
    if (g_dev != INVALID_HANDLE_VALUE) CloseHandle(g_dev);
    if (g_svc) {
        SERVICE_STATUS st;
        ControlService(g_svc, SERVICE_CONTROL_STOP, &st);
        Sleep(500);
        DeleteService(g_svc);
        CloseServiceHandle(g_svc);
    }
    if (g_scm) CloseServiceHandle(g_scm);
}

/* external hazirlik kapisi: korumali surecte Toolhelp TH32CS_SNAPMODULE
   ERROR_ACCESS_DENIED verir (admin de yetmez) -> surucu GET_MODULE
   kernel'den okur, baglam gerektirmez. Kapilar: acknex.dll + pencere + BE. */
static bool game_up_ext(DWORD pid, const char** why)
{
    if (why) *why = NULL;

    if (!module_base(pid, "acknex.dll")) {
        if (why) *why = "acknex.dll yuklenmedi (GET_MODULE)";
        return false;
    }

    WndFind w{ pid, false };
    EnumWindows(wnd_cb, (LPARAM)&w);
    if (!w.found) {
        if (why) *why = "oyun penceresi acilmadi";
        return false;
    }

    SC_HANDLE m = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (m) {
        SC_HANDLE b = OpenServiceW(m, L"BEService", SERVICE_QUERY_STATUS);
        if (b) {
            SERVICE_STATUS st;
            bool run = QueryServiceStatus(b, &st) && st.dwCurrentState == SERVICE_RUNNING;
            CloseHandle(b);
            CloseServiceHandle(m);
            if (!run) {
                if (why) *why = "BEService calismiyor";
                return false;
            }
        } else CloseServiceHandle(m);
    }
    return true;
}

// external bekleme: GET_MODULE kapisi (Toolhelp yok)
static DWORD wait_game_ext()
{
    const char* why = NULL;
    for (int i = 0; i < 1200; i++) {          // 10 dk
        DWORD found = 0;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32 pe{ sizeof(pe) };
            if (Process32First(snap, &pe)) {
                do {
                    if (!_stricmp(pe.szExeFile, ZULA_TARGET) &&
                        game_up_ext(pe.th32ProcessID, &why)) {
                        found = pe.th32ProcessID;
                        break;
                    }
                } while (Process32Next(snap, &pe));
            }
            CloseHandle(snap);
        }
        if (found) return found;
        if (GetAsyncKeyState(VK_END) & 0x8000) return 0;   // iptal
        if (why && (i % 60) == 0) log("[*] bekleniyor: %s", why);
        Sleep(500);
    }
    return 0;
}

/* ================= REPL =================
   zula> drv load|unload, pid, scan, inject, eject, auto, status, quit
   Her komut tek satir sonuc dondurur; komut yoksa help.
   Hata kodlari README ile ayni: 0 ok, 1 hata, 2 durum yok. */

static void help()
{
    printf(
        "komutlar:\n"
        "  drv load      surucu yukle + dogrula\n"
        "  drv unload    surucu durdur + sil\n"
        "  pid           hedef pid + acknex tabani + cozum durumu\n"
        "  scan          offset tablosunu coz, sonucu yaz\n"
        "  inject        overlay baslat (okuma/write bagla)\n"
        "  eject         overlay kapat, handle birak\n"
        "  auto          bekle + hazir olunca inject\n"
        "  status        drv / pid / overlay / modul sayaci\n"
        "  quit          cikis\n");
}

static bool ensure_drv()
{
    if (g_dev != INVALID_HANDLE_VALUE) return true;
    if (connect()) return true;
    log("[*] surucu yukleniyor...");
    if (!install()) return false;
    return connect();
}

/* auto akisi: launcher + hazirlik kapisi + overlay baslat
   (eski otomatik akis --auto bayragina tasindi) */
static int auto_flow()
{
    if (!ensure_drv()) { log("[-] surucu yok (2)"); return 1; }

    if (find_pid(ZULA_TARGET)) log("[+] Zula zaten acik, launcher atlandi");
    else {
        log("[*] launcher baslatiliyor...");
        if (!launch_launcher()) log("[!] launcher'i elle ac");
    }

    bool retried = false;
    for (;;) {
        log("[*] Zula bekleniyor...");
        DWORD pid = wait_game_ext();
        if (!pid) {
            if (!retried) {
                retried = true;
                log("[!] oyun henuz acilmadi, launcher tekrar deneniyor...");
                if (launch_launcher()) continue;
            }
            log("[-] Zula.exe bulunamadi (10 dk) (2)");
            return 2;
        }
        log("[+] Zula.exe pid %lu", pid);
        if (!overlay_start(pid)) { Sleep(2000); continue; }

        HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
        if (h) {
            while (WaitForSingleObject(h, 1000) == WAIT_TIMEOUT)
                if (GetAsyncKeyState(VK_END) & 0x8000) break;
            CloseHandle(h);
            log("[!] surec kapandi");
        }
        overlay_stop();
    }
    return 0;
}

/* tek satir sonuc ureten komutlar */
static int cmd(const char* in)
{
    char c[128];
    size_t i = 0;
    for (; *in && i + 1 < sizeof(c); in++)       /* kucult + trim */
        if (*in != ' ' && *in != '\t' && *in != '\r' && *in != '\n') c[i++] = (char)(*in >= 'A' && *in <= 'Z' ? *in + 32 : *in);
    c[i] = 0;
    if (!c[0]) return -1;                        /* bos satir: help */

    if (!strcmp(c, "quit") || !strcmp(c, "exit") || !strcmp(c, "q")) return 100;
    if (!strcmp(c, "help") || !strcmp(c, "?")) { help(); return 0; }

    if (!strcmp(c, "drvload")) {                 /* "drv load" bosluksuz */
        if (!connect()) {
            if (!install() || !connect()) { log("[-] surucu yuklenemedi (1)"); return 1; }
        }
        log("[+] surucu bagli (0)");
        return 0;
    }
    if (!strcmp(c, "drvunload")) {               /* "drv unload" bosluksuz */
        if (g_dev == INVALID_HANDLE_VALUE) { log("[-] surucu kapali (2)"); return 2; }
        BYTE u[8]{};                            /* UNLOAD: struct'siz (sadece kod) */
        DWORD ret = 0;
        DeviceIoControl(g_dev, IOCTL_ZULA_UNLOAD, u, sizeof(u), NULL, 0, &ret, NULL);
        CloseHandle(g_dev); g_dev = INVALID_HANDLE_VALUE;
        if (g_svc) {
            SERVICE_STATUS st;
            ControlService(g_svc, SERVICE_CONTROL_STOP, &st);
            DeleteService(g_svc);
            CloseHandle(g_svc); g_svc = NULL;
        }
        log("[+] surucu indirildi (0)");
        return 0;
    }
    if (!strcmp(c, "pid")) {
        if (g_dev == INVALID_HANDLE_VALUE) connect();
        DWORD p = find_pid(ZULA_TARGET);
        if (!p) { log("[-] Zula.exe yok (2)"); return 2; }
        ULONGLONG ack = module_base(p, "acknex.dll");
        int ver = 0, n = offs_count(&ver);
        log("[+] pid=%lu acknex=%llX offsets=%d ver=%d", p, ack, n, ver);
        return 0;
    }
    if (!strcmp(c, "scan")) {
        if (!ensure_drv()) { log("[-] surucu yok (1)"); return 1; }
        DWORD p = find_pid(ZULA_TARGET);
        if (!p) { log("[-] Zula.exe yok (2)"); return 2; }
        int ver = 0, n = offs_count(&ver);
        ULONGLONG ack = module_base(p, "acknex.dll");
        if (!ack) { log("[-] acknex.dll yok (2)"); return 2; }
        if (!n || !ver) { log("[-] offsets eksik: %d alan, ver=%d (2)", n, ver); return 2; }
        log("[+] scan: %d alan, acknex=%llX, ver=%d (0)", n, ack, ver);
        return 0;
    }
    if (!strcmp(c, "inject")) {
        if (!ensure_drv()) { log("[-] surucu yok (1)"); return 1; }
        DWORD p = find_pid(ZULA_TARGET);
        if (!p) { log("[-] Zula.exe yok (2)"); return 2; }
        if (!overlay_start(p)) { log("[-] overlay yok (1)"); return 1; }
        log("[+] inject: overlay pid %lu -> hedef %lu (0)", g_ovPid, p);
        return 0;
    }
    if (!strcmp(c, "eject")) {
        if (!overlay_alive()) { log("[-] overlay kapali (2)"); return 2; }
        overlay_stop();
        log("[+] eject: handle birakildi (0)");
        return 0;
    }
    if (!strcmp(c, "status")) {
        if (g_dev == INVALID_HANDLE_VALUE) connect();   /* baglanti yoksa dene */
        int ver = 0, n = offs_count(&ver);
        DWORD p = find_pid(ZULA_TARGET);
        ULONGLONG ack = p ? module_base(p, "acknex.dll") : 0;
        int ready = (n >= 6 && ver) ? 4 : (n > 0 ? 1 : 0);
        log("[+] drv=%s pid=%lu ack=%llX overlay=%s modul=%d/4 (0)",
            g_dev != INVALID_HANDLE_VALUE ? "bagli" : "yok",
            p, ack, overlay_alive() ? "acik" : "kapali", ready);
        return 0;
    }
    if (!strcmp(c, "auto")) return auto_flow();

    log("[-] bilinmeyen komut (1)");
    help();
    return 1;
}

int main(int argc, char** argv)
{
    SetConsoleTitleA("zula loader");
    privilege(L"SeLoadDriverPrivilege");
    privilege(L"SeDebugPrivilege");

    /* otomatik akis REPL disinda: --auto */
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--auto")) {
            int r = auto_flow();
            teardown();
            return r;
        }

    /* REPL: surucuya dokunmadan baslar, komut iste */
    printf("zula loader v2 (external) - komut icin help\n");
    for (;;) {
        printf("zula> ");
        fflush(stdout);
        char line[256];
        if (!fgets(line, sizeof(line), stdin)) break;
        int r = cmd(line);
        if (r == 100) break;
    }
    teardown();
    log("[+] Kapatildi");
    return 0;
}