/* ============================================================
   mem.cpp - IOCTL OKUMA/YAZMA KATMANI (FAZ 4)
   16 IOCTL_ZULA_READ_MEMORY / WRITE_MEMORY / GET_MODULE
      sarmalayicilari. Her okuma ONCE surucu tarafinda dogrulanir
      (VirtualQueryEx YOK); hata -> 0 / false, cokme YOK.
   17 GET_MODULE ile acknex.dll tabani; bulunamazsa status'a yaz.
   18 resolve(): ENGINE_VARS + camera/me/player/matView/matProj
      oku, Off'a yaz, acknex_ver ile karsilastir. Basarisizsa
      hangi alanin kactigini TEK TEK logla.
   ============================================================ */
#include <Windows.h>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <cstdint>

#include "shared.h"      /* IOCTL + ZULA_* struct */
#include "shared_ctl.h"  /* Local\zula_ctl (15) */
#include "mem.h"
#include "ui_theme.h"    /* CtlSnap: UI arka ucu (ctl_snapshot) */

#pragma comment(lib, "version.lib")   /* GetFileVersionInfo */

Zoff g_off = {};

static HANDLE g_memDrv = INVALID_HANDLE_VALUE;

/* ---- overlay log (kanit) ---- */
static void mlog(const char* fmt, ...)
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

/* ---- shared_ctl: overlay YAZAR (15) ---- */
static Zctl* g_ctl = NULL;
static HANDLE g_ctlH = NULL;

static void ctl_open(uint64_t pid)
{
    if (g_ctl) return;
    g_ctlH = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                0, sizeof(Zctl), ZCTL_NAME);
    if (!g_ctlH) { mlog("[ctl] mapping olusturulamadi err=%lu", GetLastError()); return; }
    g_ctl = (Zctl*)MapViewOfFile(g_ctlH, FILE_MAP_WRITE, 0, 0, sizeof(Zctl));
    if (!g_ctl) { mlog("[ctl] goruntulenemedi"); CloseHandle(g_ctlH); g_ctlH = NULL; return; }
    memset(g_ctl, 0, sizeof(Zctl));
    g_ctl->magic = ZCTL_MAGIC;
    g_ctl->ver   = ZCTL_VER;
    g_ctl->pid   = (uint32_t)pid;
    snprintf(g_ctl->status, sizeof(g_ctl->status), "overlay basladi");
    mlog("[ctl] halka acildi (Local\\zula_ctl)");
}

static void ctl_status(const char* s)
{
    if (!g_ctl) return;
    snprintf(g_ctl->status, sizeof(g_ctl->status), "%s", s);
}

static void ctl_log(const char* s)
{
    if (!g_ctl) return;
    unsigned slot = g_ctl->logHead % 64;
    snprintf(g_ctl->log[slot], sizeof(g_ctl->log[0]), "%s", s);
    g_ctl->logHead++;
}

static void ctl_publish()    /* resolve sonrasi alanlar */
{
    if (!g_ctl) return;
    g_ctl->acknexBase    = g_off.base;
    g_ctl->viewAnchor    = g_off.viewAnchor;
    g_ctl->resolvedFields = (uint32_t)g_off.fields;
    g_ctl->flags |= ZF_INJECTED | ZF_PID_VALID;
    if (g_off.ok) g_ctl->flags |= ZF_OFFSETS_OK;
}

static void ctl_both(const char* s);   /* asagida tanimlanir */

void ctl_entities(int n)     /* FAZ 5: entity sayisi (loader status) */
{
    if (g_ctl) g_ctl->entityCount = (uint32_t)(n < 0 ? 0 : n);
}

bool ctl_take_menu(void)     /* ZF_REQ_MENU: bir kez yanitla ve temizle */
{
    if (!g_ctl) return false;
    if (!(g_ctl->flags & ZF_REQ_MENU)) return false;
    g_ctl->flags &= ~ZF_REQ_MENU;
    return true;
}

/* ---- UI koprusu: render thread goruntuyu alir, istekleri yazar ---- */
void ctl_snapshot(CtlSnap* out)
{
    if (!out) return;
    *out = CtlSnap{};
    if (!g_ctl || g_ctl->magic != ZCTL_MAGIC || g_ctl->ver != ZCTL_VER) return;
    out->ok         = true;
    out->flags      = g_ctl->flags;
    out->pid        = g_ctl->pid;
    out->entity     = g_ctl->entityCount;
    out->fields     = g_ctl->resolvedFields;
    out->logHead    = g_ctl->logHead;
    out->ackBase    = g_ctl->acknexBase;
    out->viewAnchor = g_ctl->viewAnchor;
    memcpy(out->status, g_ctl->status, sizeof(out->status) - 1);
    out->status[sizeof(out->status) - 1] = '\0';
}

void ctl_req_rescan(void) { if (g_ctl) g_ctl->flags |= ZF_REQ_RESCAN; }
void ctl_req_eject(void)  { if (g_ctl) g_ctl->flags |= ZF_REQ_EJECT; }

uint32_t ctl_take_req(uint32_t mask)   /* istek bitlerini oku + temizle */
{
    if (!g_ctl) return 0;
    uint32_t got = g_ctl->flags & mask;
    g_ctl->flags &= ~mask;
    return got;
}

/* ================= sessiz tazeleme (me/player/anchor sonradan dolar) ==== */
void off_refresh(uint64_t pid)
{
    if (!g_off.base || !mem_ready()) return;
    static const struct { const char* name; uint64_t rva; uint64_t* dst; } t[] = {
        { "camera",  0x252088, &g_off.camera  },
        { "me",      0x252098, &g_off.me      },
        { "player",  0x252124, &g_off.player  },
        { "matView", 0x252174, &g_off.matView },
        { "matProj", 0x25217C, &g_off.matProj },
    };
    int good = 0;
    char msg[192];
    for (int i = 0; i < 5; i++) {
        bool ok = false;
        uint32_t v = mem_read32(pid, g_off.base + t[i].rva, &ok);
        uint64_t nv = (ok && v) ? v : 0;
        if (nv != *t[i].dst) {
            snprintf(msg, sizeof(msg), "[refresh] %s %s = 0x%llX", t[i].name,
                     nv ? "doldu" : "sifirlandi", (unsigned long long)nv);
            ctl_both(msg);
            *t[i].dst = nv;
        }
        if (*t[i].dst) good++;
    }
    {
        bool ok = false;
        uint32_t av = mem_read32(pid, g_off.base + 0x27FFB8, &ok);
        /* ActiveView kare sonunda sifirlanir: gecici 0 son gecerli degeri ezmesin. */
        uint64_t nv = (ok && av) ? (uint64_t)av : g_off.viewAnchor;
        if (nv != g_off.viewAnchor) {
            snprintf(msg, sizeof(msg), "[refresh] viewAnchor = 0x%llX",
                     (unsigned long long)nv);
            ctl_both(msg);
            g_off.viewAnchor = nv;
        }
    }
    if (good != g_off.fields) {
        g_off.fields = good;
        g_off.ok = (good == 5) && g_off.verOk;
        snprintf(msg, sizeof(msg), "resolve: %d/5 alan, ver=OK", good);
        ctl_status(msg);
        ctl_publish();
    }
}

static void ctl_both(const char* s)   /* hem halkaya hem overlay.log'a */
{
    ctl_log(s);
    mlog("%s", s);
}

/* ================= 16: IOCTL sarmalayicilari ================= */

bool mem_open()
{
    if (g_memDrv != INVALID_HANDLE_VALUE) return true;
    g_memDrv = CreateFileA(ZULA_WIN32_NAME, GENERIC_READ | GENERIC_WRITE,
                           0, NULL, OPEN_EXISTING, 0, NULL);
    if (g_memDrv == INVALID_HANDLE_VALUE)
        g_memDrv = CreateFileA(ZULA_GLOBAL_NAME, GENERIC_READ | GENERIC_WRITE,
                               0, NULL, OPEN_EXISTING, 0, NULL);
    if (g_memDrv == INVALID_HANDLE_VALUE) {
        mlog("[mem] surucu acilamadi err=%lu", GetLastError());
        return false;
    }
    mlog("[mem] surucu handle acildi");
    return true;
}

void mem_close()
{
    if (g_memDrv != INVALID_HANDLE_VALUE) { CloseHandle(g_memDrv); g_memDrv = INVALID_HANDLE_VALUE; }
}

bool mem_ready()
{
    return g_memDrv != INVALID_HANDLE_VALUE;
}

uint64_t mem_module(uint64_t pid, const wchar_t* name)
{
    if (!mem_ready()) return 0;
    ZULA_GET_MODULE gm;
    memset(&gm, 0, sizeof(gm));
    gm.Pid = (ULONG)pid;
    wcsncpy_s(gm.ModuleName, name, _TRUNCATE);
    DWORD ret = 0;
    if (!DeviceIoControl(g_memDrv, IOCTL_ZULA_GET_MODULE,
                         &gm, sizeof(gm), &gm, sizeof(gm), &ret, NULL))
        return 0;
    return (uint64_t)gm.Base;
}

/* driver: out = RW_HDR + n dondurur (src/driver.cpp CTL_READ) */
#define RW_HDR FIELD_OFFSET(ZULA_READ_MEMORY, Data)   /* pack(8) -> 24 */

static uint32_t g_rdN = 0;        /* IOCTL read sayaci (fps kaniti) */
uint32_t mem_reads(void) { return g_rdN; }

bool mem_read(uint64_t pid, uint64_t addr, void* buf, size_t n)
{
    if (!mem_ready() || !buf || n == 0) return false;
    g_rdN++;

    /* giris + cikis tamponu: header (24) + veri */
    size_t total = RW_HDR + n;
    ZULA_READ_MEMORY* r = (ZULA_READ_MEMORY*)malloc(total);
    if (!r) return false;
    memset(r, 0, total);
    r->Pid     = (ULONG)pid;
    r->Address = addr;
    r->Size    = n;

    DWORD ret = 0;
    BOOL ok = DeviceIoControl(g_memDrv, IOCTL_ZULA_READ_MEMORY,
                              r, (DWORD)total, r, (DWORD)total, &ret, NULL);
    if (ok && ret >= RW_HDR + n)
        memcpy(buf, r->Data, n);   /* surucu kopyaladi */
    else
        memset(buf, 0, n);         /* hata -> 0, cokme YOK (16) */
    free(r);
    return ok && ret >= RW_HDR + n;
}

bool mem_write(uint64_t pid, uint64_t addr, const void* buf, size_t n)
{
    if (!mem_ready() || !buf || n == 0) return false;
    size_t total = RW_HDR + n;
    ZULA_WRITE_MEMORY* w = (ZULA_WRITE_MEMORY*)malloc(total);
    if (!w) return false;
    memset(w, 0, total);
    w->Pid     = (ULONG)pid;
    w->Address = addr;
    w->Size    = n;
    memcpy(w->Data, buf, n);
    DWORD ret = 0;
    BOOL ok = DeviceIoControl(g_memDrv, IOCTL_ZULA_WRITE_MEMORY,
                              w, (DWORD)total, w, (DWORD)total, &ret, NULL);
    free(w);
    return ok != FALSE;
}

uint32_t mem_read32(uint64_t pid, uint64_t addr, bool* ok)
{
    uint32_t v = 0;
    bool r = mem_read(pid, addr, &v, 4);
    if (ok) *ok = r;
    return r ? v : 0;
}

/* ================= 18: acknex_ver karsilastirmasi ================= */

/* beklenen: offsets.ini -> acknex_ver=<FileVersion>_<SizeOfImage>
   bulunan : FileVersion (disk acknex.dll) + SizeOfImage (bellek PE) */
static bool ver_check(uint64_t pid, uint64_t base, char* expOut, size_t expN)
{
    /* 1) beklenen deger - offsets.ini */
    char expect[128] = "";
    {
        FILE* f = fopen("C:\\zula\\offsets.ini", "r");
        if (f) {
            char line[256];
            while (fgets(line, sizeof(line), f)) {
                if (strncmp(line, "acknex_ver=", 11) == 0) {
                    char* v = line + 11;
                    size_t l = strlen(v);
                    while (l && (v[l-1] == '\n' || v[l-1] == '\r')) v[--l] = 0;
                    snprintf(expect, sizeof(expect), "%s", v);
                    break;
                }
            }
            fclose(f);
        }
    }
    if (!expect[0]) {
        snprintf(expOut, expN, "offsets.ini acknex_ver YOK");
        return false;
    }

    /* 2) FileVersion: diskteki C:\zula\Game\acknex.dll */
    char ver[64] = "";
    {
        DWORD sz = GetFileVersionInfoSizeA("C:\\zula\\Game\\acknex.dll", NULL);
        if (sz) {
            char* buf = (char*)malloc(sz);
            if (buf) {
                if (GetFileVersionInfoA("C:\\zula\\Game\\acknex.dll", 0, sz, buf)) {
                    VS_FIXEDFILEINFO* fi = NULL;
                    UINT ln = 0;
                    if (VerQueryValueA(buf, "\\", (void**)&fi, &ln) && fi) {
                        snprintf(ver, sizeof(ver), "%u.%u.%u.%u",
                                 (unsigned)(fi->dwFileVersionMS >> 16),
                                 (unsigned)(fi->dwFileVersionMS & 0xFFFF),
                                 (unsigned)(fi->dwFileVersionLS >> 16),
                                 (unsigned)(fi->dwFileVersionLS & 0xFFFF));
                    }
                }
                free(buf);
            }
        }
    }
    if (!ver[0]) { snprintf(expOut, expN, "FileVersion okunamadi (disk)"); return false; }

    /* 3) SizeOfImage: bellekteki PE basligi (ASLR'den bagimsiz) */
    bool ok = false;
    uint32_t e_lfanew = mem_read32(pid, base + 0x3C, &ok);
    if (!ok || e_lfanew < 0x40 || e_lfanew > 0x1000) {
        snprintf(expOut, expN, "PE e_lfanew okunamadi");
        return false;
    }
    IMAGE_NT_HEADERS32 nt;
    memset(&nt, 0, sizeof(nt));
    if (!mem_read(pid, base + e_lfanew, &nt, sizeof(nt)) ||
        nt.Signature != IMAGE_NT_SIGNATURE) {
        snprintf(expOut, expN, "PE imzasi okunamadi");
        return false;
    }
    char found[128];
    snprintf(found, sizeof(found), "%s_%08X",
             ver, nt.OptionalHeader.SizeOfImage);

    if (strcmp(found, expect) != 0) {
        snprintf(expOut, expN, "beklenen=%s bulunan=%s", expect, found);
        return false;
    }
    snprintf(expOut, expN, "%s", found);
    return true;
}

/* ================= 18: resolve ================= */

bool off_resolve(uint64_t pid)
{
    ctl_open(pid);            /* ilk cagirista halkayi ac (15) */
    memset(&g_off, 0, sizeof(g_off));
    char msg[256];

    /* 17: GET_MODULE ile acknex.dll tabani */
    uint64_t base = mem_module(pid, L"acknex.dll");
    if (!base) {
        ctl_status("resolve: acknex.dll YOK (GET_MODULE)");
        ctl_both("[mem] GET_MODULE acknex.dll BULUNAMADI - scan=2");
        return false;
    }
    g_off.base = base;
    g_off.engineVars = base + 0x251770;   /* ENGINE_VARS (00A4C000) */
    snprintf(msg, sizeof(msg), "[resolve] acknex_base=0x%llX engineVars=0x%llX",
             (unsigned long long)base, (unsigned long long)g_off.engineVars);
    ctl_both(msg);

    /* acknex_ver karsilastirmasi (FAZ 0: uyusmazsa YUKSEK SESLE + DUR) */
    char verInfo[192];
    g_off.verOk = ver_check(pid, base, verInfo, sizeof(verInfo));
    if (!g_off.verOk) {
        snprintf(msg, sizeof(msg),
                 "[!] acknex_ver UYUMSUZ - DUR: %s", verInfo);
        ctl_both(msg);                     /* yuksek sesle logla */
        ctl_status("resolve DUR: acknex_ver uyumsuz");
        return false;
    }
    snprintf(msg, sizeof(msg), "[+] acknex_ver eslesti: %s", verInfo);
    ctl_both(msg);

    /* 18: ENGINE_VARS alanlarini TEK TEK oku */
    struct { const char* name; uint64_t rva; uint64_t* dst; } t[] = {
        { "camera",  0x252088, &g_off.camera  },   /* EV+0x918 */
        { "me",      0x252098, &g_off.me      },   /* EV+0x928 */
        { "player",  0x252124, &g_off.player  },   /* EV+0x9B4 */
        { "matView", 0x252174, &g_off.matView },   /* EV+0xA04 */
        { "matProj", 0x25217C, &g_off.matProj },   /* EV+0xA0C */
    };
    int good = 0;
    for (int i = 0; i < 5; i++) {
        bool ok = false;
        uint32_t v = mem_read32(pid, base + t[i].rva, &ok);
        if (ok && v != 0) {
            *t[i].dst = v;
            good++;
            snprintf(msg, sizeof(msg), "[resolve] %s OK = 0x%llX (base+0x%llX)",
                     t[i].name, (unsigned long long)v,
                     (unsigned long long)t[i].rva);
        } else {
            /* hangi alanin kactigini tek tek logla (18) */
            snprintf(msg, sizeof(msg),
                     "[resolve] %s OKUMADI (base+0x%llX) - ok=%d deger=0x%X",
                     t[i].name, (unsigned long long)t[i].rva, ok ? 1 : 0, v);
        }
        ctl_both(msg);
    }
    g_off.fields = good;

    /* aktif view anchor (FAZ 6 yazma hedefi): *(base+0x27FFB8) */
    {
        bool ok = false;
        uint32_t av = mem_read32(pid, base + 0x27FFB8, &ok);
        g_off.viewAnchor = ok ? av : 0;
        snprintf(msg, sizeof(msg), "[resolve] viewAnchor = 0x%llX (ok=%d)",
                 (unsigned long long)g_off.viewAnchor, ok ? 1 : 0);
        ctl_both(msg);
    }

    g_off.ok = (good == 5) && g_off.verOk;
    snprintf(msg, sizeof(msg), "resolve: %d/5 alan, ver=OK", good);
    ctl_status(msg);
    ctl_publish();

    snprintf(msg, sizeof(msg), "[resolve] tamam: %d/5 alan okundu", good);
    ctl_both(msg);
    return g_off.ok;
}
/* ================= yeni eklenen fonksiyonlar ================= */

bool mem_read_float(uint64_t pid, uint64_t addr, float* value, bool* ok)
{
    if (!value) {
        if (ok) *ok = false;
        return false;
    }
    
    uint32_t int_value;
    bool read_ok = false;
    int_value = mem_read32(pid, addr, &read_ok);
    
    if (read_ok) {
        memcpy(value, &int_value, sizeof(float));
        if (ok) *ok = true;
        return true;
    } else {
        *value = 0.0f;
        if (ok) *ok = false;
        return false;
    }
}

bool mem_write32(uint64_t pid, uint64_t addr, uint32_t value, bool* ok)
{
    bool write_ok = mem_write(pid, addr, &value, sizeof(uint32_t));
    if (ok) *ok = write_ok;
    return write_ok;
}