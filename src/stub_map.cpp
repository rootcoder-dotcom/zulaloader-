/* ============================================================
   stub_map.cpp - zuladrv2 IOCTL zinciri ile shinput_stub.dll
   manuel-map enjektoru (BE usermode handle engelini kernel ile bypass).

   Kullanim:
     stub_map.exe [dll_yolu] [pid]
       dll_yolu yoksa: exe ile ayni klasor\shinput_stub.dll
       pid yoksa    : zula.exe 300sn beklenir

   Akis (old/test_inject.cpp ile ayni kanitlanmis zincir):
     1) cihaz ac  \\.\zuladrv2  (olmazsa GLOBALROOT)
     2) VERIFY_VERSION -> ZULA_MAGIC
     3) zula.exe'yi bekle
     4) dll dosyasini oku
     5) ALLOC staging (hedefte PAGE_READWRITE)
     6) WRITE dll baytlari (parca parca)
     7) MAP      -> Base / Entry / ImageSize
     8) READ entry ilk 16 bayt (image kopyalandi kaniti)
     9) CREATE_THREAD(Start=Entry, Parameter=0)
        -> zula_entry: VirtualQuery ile tabani bulur,
           _DllMainCRTStartup(base, ATTACH, 0) -> CRT + DllMain
    10) C:\zula\shinput.log kaniti bekle

   Derleme: vcvars32 -> build\shinput\stub_map.exe
   Cikis: 0 = haritalandi + DllMain kaniti alindi
   ============================================================ */
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <winioctl.h>      /* CTL_CODE (shared.h IOCTL tanimlari) */
#include <tlhelp32.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <string>
#include <vector>
#include "shared.h"

/* driver.cpp ile ayni: ZULA_READ_MEMORY.Data offseti (pack(8) -> 24) */
#define RW_HDR FIELD_OFFSET(ZULA_READ_MEMORY, Data)

/* ---------- log ---------- */
static void flog(const char* fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    printf("%s", buf);
    fflush(stdout);
    FILE* f = fopen("C:\\zula\\shinput.log", "a");
    if (f) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(f, "[%02d:%02d:%02d] [mp] %s",
                t.wHour, t.wMinute, t.wSecond, buf);
        fclose(f);
    }
}

static bool io(HANDLE dev, DWORD code, void* in, DWORD inLen,
               void* out, DWORD outLen, DWORD* br)
{
    DWORD dummy = 0;
    BOOL r = DeviceIoControl(dev, code, in, inLen, out, outLen,
                             br ? br : &dummy, NULL);
    if (!r)
        flog("[mp] DeviceIoControl 0x%08lX basarisiz: %lu\n",
             code, GetLastError());
    return r != 0;
}

static HANDLE open_dev()
{
    HANDLE h = CreateFileA(ZULA_WIN32_NAME, GENERIC_READ | GENERIC_WRITE,
                           0, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) return h;
    flog("[mp] %s acilamadi (%lu), GLOBALROOT deneniyo\n",
         ZULA_WIN32_NAME, GetLastError());
    h = CreateFileA(ZULA_GLOBAL_NAME, GENERIC_READ | GENERIC_WRITE,
                    0, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) return h;
    flog("[mp] GLOBALROOT de acilamadi (%lu)\n", GetLastError());
    return INVALID_HANDLE_VALUE;
}

static DWORD wait_zula(DWORD pid)
{
    if (pid) return pid;
    for (int i = 0; i < 3000; i++) {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32 pe;
            pe.dwSize = sizeof(pe);
            if (Process32First(snap, &pe)) {
                do {
                    if (_stricmp(pe.szExeFile, "zula.exe") == 0) {
                        pid = pe.th32ProcessID;
                        break;
                    }
                } while (Process32Next(snap, &pe));
            }
            CloseHandle(snap);
        }
        if (pid) break;
        Sleep(100);
    }
    return pid;
}

/* shinput.log'a YENI satir geldi mi (kanit). Baslangicta dosya
   boyutu isaretlenir; yalnizca o noktadan sonraki icerik aranir
   (eski gunlerin satirlari ile yanlis pozitif olmasin). */
static long g_logMark = 0;

static void log_mark()
{
    FILE* f = fopen("C:\\zula\\shinput.log", "rb");
    if (!f) { g_logMark = 0; return; }
    fseek(f, 0, SEEK_END);
    g_logMark = ftell(f);
    fclose(f);
}

static bool log_has(const char* needle)
{
    FILE* f = fopen("C:\\zula\\shinput.log", "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz > g_logMark) {
        if (sz - g_logMark > 65536) fseek(f, sz - 65536, SEEK_SET);
        else fseek(f, g_logMark, SEEK_SET);
    } else {
        fclose(f);
        return false;                  /* isaret sonrasi hic satir yok */
    }
    std::string s;
    char b[4096];
    size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0) s.append(b, n);
    fclose(f);
    return s.find(needle) != std::string::npos;
}

int main(int argc, char** argv)
{
    char dllPath[MAX_PATH] = { 0 };
    if (argc >= 2) lstrcpynA(dllPath, argv[1], MAX_PATH);
    else {
        GetModuleFileNameA(NULL, dllPath, MAX_PATH);
        char* slash = strrchr(dllPath, '\\');
        if (slash) *(slash + 1) = 0;
        lstrcatA(dllPath, "shinput_stub.dll");
    }
    DWORD pidArg = argc >= 3 ? (DWORD)strtoul(argv[2], NULL, 10) : 0;

    flog("[mp] basladi dll=%s pid=%lu\n", dllPath, pidArg);
    log_mark();      /* kanit aramasini BU calistirmadan itibaren sinirla */

    /* 1) cihaz */
    HANDLE dev = open_dev();
    if (dev == INVALID_HANDLE_VALUE) {
        flog("[mp] surucu yok - once kdmapper calistir (yukari admin)\n");
        return 2;
    }

    /* 2) surucu dogrulama */
    {
        ZULA_VERIFY v = {};
        DWORD br = 0;
        if (!io(dev, IOCTL_ZULA_VERIFY_VERSION, &v, sizeof(v),
                &v, sizeof(v), &br)) { CloseHandle(dev); return 2; }
        if (v.Magic != ZULA_MAGIC) {
            flog("[mp] surucu magic hatali: %08lX\n", v.Magic);
            CloseHandle(dev);
            return 2;
        }
        flog("[mp] surucu OK ver=%08lX\n", v.Version);
    }

    /* 3) hedef */
    DWORD pid = wait_zula(pidArg);
    if (!pid) {
        flog("[mp] zula.exe 300sn icinde bulunamadi\n");
        CloseHandle(dev);
        return 1;
    }
    flog("[mp] hedef pid=%lu\n", pid);

    /* 4) dll dosyasi */
    HANDLE hf = CreateFileA(dllPath, GENERIC_READ, FILE_SHARE_READ,
                            NULL, OPEN_EXISTING, 0, NULL);
    if (hf == INVALID_HANDLE_VALUE) {
        flog("[mp] dll okunamadi: %s err=%lu\n", dllPath, GetLastError());
        CloseHandle(dev);
        return 1;
    }
    LARGE_INTEGER fsz;
    GetFileSizeEx(hf, &fsz);
    if (fsz.QuadPart < 0x200 || fsz.QuadPart > 64 * 1024 * 1024) {
        flog("[mp] dll boyutu gecersiz: %lld\n", (long long)fsz.QuadPart);
        CloseHandle(hf); CloseHandle(dev);
        return 1;
    }
    std::vector<unsigned char> dll((size_t)fsz.QuadPart);
    DWORD rd = 0;
    if (!ReadFile(hf, dll.data(), (DWORD)dll.size(), &rd, NULL) ||
        rd != dll.size()) {
        flog("[mp] dll okuma hatasi err=%lu\n", GetLastError());
        CloseHandle(hf); CloseHandle(dev);
        return 1;
    }
    CloseHandle(hf);
    flog("[mp] dll okundu: %llu bayt\n", (unsigned long long)dll.size());

    /* 5) staging ALLOC */
    ZULA_ALLOC_MEMORY a = {};
    a.Pid = pid;
    a.Size = dll.size();
    a.Protection = PAGE_READWRITE;
    DWORD br = 0;
    if (!io(dev, IOCTL_ZULA_ALLOC_MEMORY, &a, sizeof(a), &a, sizeof(a),
            &br) || !a.Address) {
        flog("[mp] ALLOC basarisiz\n");
        CloseHandle(dev);
        return 1;
    }
    flog("[mp] staging=%llX\n", a.Address);

    /* 6) WRITE (parca parca) */
    {
        const size_t CHUNK = 64 * 1024;
        std::vector<unsigned char> wbuf(RW_HDR + CHUNK);
        ZULA_WRITE_MEMORY* w = (ZULA_WRITE_MEMORY*)wbuf.data();
        size_t off = 0;
        while (off < dll.size()) {
            size_t n = dll.size() - off;
            if (n > CHUNK) n = CHUNK;
            memset(wbuf.data(), 0, RW_HDR);
            w->Pid = pid;
            w->Address = a.Address + off;
            w->Size = n;
            memcpy(w->Data, dll.data() + off, n);
            if (!io(dev, IOCTL_ZULA_WRITE_MEMORY, w,
                    (DWORD)(RW_HDR + n), NULL, 0, NULL)) {
                flog("[mp] WRITE basarisiz off=%llu\n",
                     (unsigned long long)off);
                CloseHandle(dev);
                return 1;
            }
            off += n;
        }
        flog("[mp] dll hedefe yazildi (%llu bayt)\n",
             (unsigned long long)dll.size());
    }

    /* 7) MAP */
    ZULA_MANUAL_MAP m = {};
    m.Pid = pid;
    m.DataVa = a.Address;
    m.DataSize = dll.size();
    if (!io(dev, IOCTL_ZULA_MANUAL_MAP_DLL, &m, sizeof(m), &m, sizeof(m),
            &br)) {
        flog("[mp] MANUAL_MAP basarisiz\n");
        CloseHandle(dev);
        return 1;
    }
    flog("[mp] map base=%llX entry=%llX size=%llX\n",
         m.Base, m.Entry, m.ImageSize);
    if (m.Base == 0 || m.Base > 0xFFFFFFFFULL || m.Entry == m.Base) {
        flog("[mp] map sonucu gecersiz\n");
        CloseHandle(dev);
        return 1;
    }

    /* 7b) staging'i sil: artik kopya image'da, RW tampondaki PE
       baytlari (MZ/PE imzasi) BE hafiza taramasina yakalanmasin */
    {
        const size_t CHUNK = 64 * 1024;
        std::vector<unsigned char> zbuf(RW_HDR + CHUNK, 0);
        ZULA_WRITE_MEMORY* w = (ZULA_WRITE_MEMORY*)zbuf.data();
        size_t off = 0;
        while (off < dll.size()) {
            size_t n = dll.size() - off;
            if (n > CHUNK) n = CHUNK;
            w->Pid = pid;
            w->Address = a.Address + off;
            w->Size = n;
            if (!io(dev, IOCTL_ZULA_WRITE_MEMORY, w,
                    (DWORD)(RW_HDR + n), NULL, 0, NULL))
                break;
            off += n;
        }
        flog("[mp] staging temizlendi (%llu bayt)\n",
             (unsigned long long)off);
    }

    /* 8) entry ilk 16 bayt (image kopyalandi kaniti) */
    {
        std::vector<unsigned char> rbuf(RW_HDR + 16);
        ZULA_READ_MEMORY* r = (ZULA_READ_MEMORY*)rbuf.data();
        r->Pid = pid;
        r->Address = m.Entry;
        r->Size = 16;
        if (io(dev, IOCTL_ZULA_READ_MEMORY, r, (DWORD)(RW_HDR + 16),
               r, (DWORD)(RW_HDR + 16), &br) && br >= RW_HDR + 16) {
            bool allz = true;
            for (int i = 0; i < 16; i++) if (r->Data[i]) allz = false;
            if (allz) {
                flog("[mp] entry tamamen 0 - image kopyalanmadi\n");
                CloseHandle(dev);
                return 1;
            }
            flog("[mp] entry kaniti OK: %02X %02X %02X %02X ...\n",
                 r->Data[0], r->Data[1], r->Data[2], r->Data[3]);
        } else {
            flog("[mp] entry READ basarisiz (devam)\n");
        }
    }

    /* 9) THREAD: zula_entry -> CRT + DllMain */
    ZULA_CREATE_THREAD t = {};
    t.Pid = pid;
    t.Start = m.Entry;
    t.Parameter = 0;
    t.CreateSuspended = 0;
    if (!io(dev, IOCTL_ZULA_CREATE_THREAD, &t, sizeof(t), &t, sizeof(t),
            &br)) {
        flog("[mp] CREATE_THREAD basarisiz\n");
        CloseHandle(dev);
        return 1;
    }
    flog("[mp] thread olusturuldu - DllMain kaniti bekleniyor (15sn)\n");

    /* 10) kanit */
    bool ok = false;
    for (int i = 0; i < 30; i++) {
        Sleep(500);
        if (log_has("[dd] stub haritalandi")) { ok = true; break; }
    }
    if (ok) {
        flog("[mp] TAMAM - DllMain calisti (IAT yamasi logda)\n");
    } else {
        flog("[mp] DllMain KANITI YOK - thread/calismama var\n");
    }

    CloseHandle(dev);
    return ok ? 0 : 1;
}
