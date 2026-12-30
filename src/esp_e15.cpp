/* ============================================================
   esp_e15.cpp - Zula ESP silhouette + render flag layer.
   Fail-closed, ASCII-only comments, no in-frame heap allocation.
   Evidence anchors are documented in docs/acknex_anchors.md.
   ============================================================ */
#include <Windows.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdarg>
#include <cstdint>
#include <cmath>
#include <algorithm>
#include "imgui.h"
#include "ui_theme.h"
#include "shared_ctl.h"

extern void esp_e15_get_viewport(float* vx, float* vy, float* vw, float* vh);
extern volatile bool g_open;
/* bbox kutusu katmani (src/esp_box.cpp) */
extern bool esp_box_active(void);
extern bool esp_box_rect(uintptr_t ptr, float* out);

/* ---------------- evidence-based constants ---------------- */
#define E15_EV_RVA          0x251770u   /* ENGINE_VARS, .data, 0xAF4 bytes */
#define E15_EV_SIZE         0xAF4u
#define E15_EV_CAMERA       0x918u
#define E15_EV_ME           0x928u
#define E15_EV_PLAYER       0x9B4u
#define E15_EV_MATVIEW      0xA04u
#define E15_EV_MATPROJ      0xA0Cu
#define E15_EV_MATVIEWPROJ  0xA14u
#define E15_LIST_RVA        0x273E80u
#define E15_HEAPMIN_RVA     0x273E84u
#define E15_HEAPMAX_RVA     0x273E88u
#define E15_ACTIVEVIEW_RVA  0x27FFB8u
#define E15_RENDERVIEW_RVA  0x252090u
#define E15_CAMERA_RVA      0x252088u
#define E15_CAMPOS_RVA      0x27FC6Cu
#define E15_HITENT_RVA      0x25209Cu

#define E15_FLAG_BIT        0x4000u
#define E15_MAX_WALK        1024      /* list has many weapon/suit entities before players */
#define E15_REPEAT_WIN      8
#define E15_MAX_ENT         128
#define E15_MAX_TRK         128
#define E15_BASE_N          64
#define E15_PROBE_MAX       96
#define E15_HULL_PTS        48
#define E15_HP_MAX          200.0f
#define E15_UNITS_PER_M     100.0f
#define E15_CLASS_ENTITY_A  0x04u
#define E15_CLASS_ENTITY_B  0x05u
#define E15_CLASS_VIEW      0x16u
#define E15_SPAWN_JUMP      300.0f
#define E15_NEAR_MODEL_M    25.0f
#define E15_MAX_FRAME_MS    9.0f
#define E15_NEAR_INFO_UNITS 6000.0f    /* 60 m: hp bar + name only */
#define E15_FAR_CULL_UNITS  30000.0f   /* 300 m: no measure / no draw */
#define E15_MAX_DRAW        24
#define E15_WIN             0x40u      /* per-entity batched read window */
#define E15_LIST_REFRESH    15         /* walk structure refresh cadence */
/* Authoritative entity layout (Acknex 8.4.6.1, verified offsets):
   ENTITY + 0x04 = next, + 0x08 = name(char*), + 0x260 = character/model
   data ptr; model data + 0x10 = file name (.mdl); ENTITY + 0x3DC = world
   position (3 x float, engine order X,Z,Y). */
#define E15_ENT_MODEL       0x260u
#define E15_MODEL_NAME      0x10u
#define E15_ENT_POS         0x3DCu

/* ---------------- telemetry globals (ui_theme.h) ---------------- */
float g_e15_last_ms = 0.f;
int   g_e15_nodes = 0;
int   g_e15_drawn = 0;
int   g_e15_reads_s = 0;
int   g_e15_stat_proj = 0, g_e15_stat_box = 0, g_e15_stat_fill = 0, g_e15_stat_snap = 0;
int   g_e15_stat_name = 0, g_e15_stat_dist = 0, g_e15_stat_hp = 0, g_e15_stat_hp_valid = 0;
int   g_e15_stat_dot = 0, g_e15_stat_head = 0, g_e15_stat_shadow = 0, g_e15_stat_dash = 0;
int   g_e15_stat_team = 0, g_e15_stat_enemy = 0, g_e15_stat_unk = 0, g_e15_stat_noviz = 0;
int   g_e15_stat_circle = 0, g_e15_stat_cross = 0, g_e15_stat_mono = 0;
int   g_e15_stat_weapon = 0, g_e15_stat_arrow = 0, g_e15_stat_aim = 0;
int   g_e15_stat_aim_circle = 0, g_e15_stat_filt_enemy = 0, g_e15_stat_filt_team = 0;
int   g_e15_stat_filt_self = 0, g_e15_stat_visfade = 0, g_e15_stat_behind = 0;
int   g_e15_stat_hud = 0, g_e15_stat_hidemenu = 0;
float g_e15_stat_thick = 0.f, g_e15_stat_font = 0.f, g_e15_stat_namew = 0.f;
float g_e15_stat_circle_r = 0.f, g_e15_stat_cross_len = 0.f, g_e15_stat_cross_gap = 0.f;
float g_e15_stat_h_near = 0.f, g_e15_stat_h_far = 0.f;
float g_e15_stat_aim_r = 0.f;
static float g_aimFovPx = 0.f;    /* son kare FOV yaricapi (cember icin) */
int   g_e15_aim_target_ok = 0;

/* selfcheck kumulatif sayaclari (Local\zula_self icin) */
static double g_selfBoxHSum = 0.0;

/* ---------------- D1 per-frame instrumentation ---------------- */
static volatile LONG g_ctr_eng_calls = 0;   /* guarded indirect engine calls */
static volatile LONG g_ctr_log_lines = 0;   /* e15_log lines emitted */
static double g_pt_total_us = 0.0;          /* whole esp_e15_frame */
static double g_pt_read_us = 0.0;           /* gather + team + matrix + cam */
static double g_pt_sample_us = 0.0;         /* silhouette vertex/bone collect */
static double g_pt_project_us = 0.0;        /* world -> screen projection */
static double g_pt_draw_us = 0.0;           /* ImGui draw list emission */
static double g_pt_log_us = 0.0;            /* e15_log -> file append (buffered) */

static ULONGLONG s_qpcFreq = 0;
static double e15_now_us(void)
{
    LARGE_INTEGER c, f;
    if (s_qpcFreq == 0) {
        QueryPerformanceFrequency(&f);
        s_qpcFreq = (ULONGLONG)f.QuadPart;
    }
    QueryPerformanceCounter(&c);
    if (s_qpcFreq == 0) return 0.0;
    return (double)c.QuadPart * 1000000.0 / (double)s_qpcFreq;
}

/* ---------------- logging (stack only, buffered) ---------------- */
/* Ring buffer: in-frame logging never touches the file. A 1 Hz flusher
   drains accumulated lines in one open/append/close cycle. */
#define E15_LOG_BUF_N     256
#define E15_LOG_BUF_LEN   560
static char    s_logBuf[E15_LOG_BUF_N][E15_LOG_BUF_LEN];
static volatile LONG s_logHead = 0;          /* monotonik satir sayaci */
static volatile LONG s_logFlushUntil = 0;    /* 0 = flush engelli (henuz 1 sn) */

static void raw_log_file(const char* path, const char* msg)
{
    if (!path || !msg) return;
    char line[768];
    SYSTEMTIME t;
    GetLocalTime(&t);
    int n = snprintf(line, sizeof(line), "[%02d:%02d:%02d] %s\r\n",
                     (int)t.wHour, (int)t.wMinute, (int)t.wSecond, msg);
    if (n <= 0) return;
    if (n > (int)sizeof(line)) n = (int)sizeof(line);
    HANDLE h = CreateFileA(path, FILE_APPEND_DATA,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    WriteFile(h, line, (DWORD)n, &wr, NULL);
    CloseHandle(h);
}

static ULONGLONG s_lastFlushMs = 0;

/* Batched flusher: drains ring buffer lines into cheat.log in one append.
   Called at most once per second; in-frame cost is a single open/write/close
   for the whole batch, never one open per line. */
static void e15_flush(void)
{
    LONG head = InterlockedCompareExchange(&s_logHead, 0, 0);
    LONG until = InterlockedCompareExchange(&s_logFlushUntil, 0, 0);
    if (head <= until) { s_logFlushUntil = head; return; }
    if (head - until > E15_LOG_BUF_N) until = head - E15_LOG_BUF_N;

    double t0 = e15_now_us();
    HANDLE h = CreateFileA("C:\\zula\\cheat.log", FILE_APPEND_DATA,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        for (LONG i = until; i < head; i++) {
            const char* line = s_logBuf[i % E15_LOG_BUF_N];
            DWORD len = (DWORD)strlen(line);
            DWORD wr = 0;
            WriteFile(h, line, len, &wr, NULL);
        }
        CloseHandle(h);
    }
    s_logFlushUntil = head;
    g_pt_log_us += e15_now_us() - t0;
}

static void e15_log(const char* fmt, ...)
{
    char b[E15_LOG_BUF_LEN];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    b[sizeof(b) - 1] = 0;

    SYSTEMTIME t;
    GetLocalTime(&t);
    char line[576];
    int n = snprintf(line, sizeof(line), "[%02d:%02d:%02d] %s\r\n",
                     (int)t.wHour, (int)t.wMinute, (int)t.wSecond, b);
    if (n <= 0) return;

    LONG head = InterlockedIncrement(&s_logHead) - 1;
    memcpy(s_logBuf[head % E15_LOG_BUF_N], line, sizeof(s_logBuf[0]));
    s_logBuf[head % E15_LOG_BUF_N][sizeof(s_logBuf[0]) - 1] = 0;
    InterlockedIncrement(&g_ctr_log_lines);

    ULONGLONG now = GetTickCount64();
    if (!s_lastFlushMs || now - s_lastFlushMs >= 1000) {
        s_lastFlushMs = now;
        e15_flush();
    }
}

/* ---------------- safe memory access (range + align + class) ---------------- */
static volatile LONG g_e15_reads = 0;
static volatile LONG g_e15_writes = 0;
static ULONGLONG g_last_fail_log = 0;

static bool page_readable(DWORD prot)
{
    DWORD p = prot & 0xFFu;
    return p == PAGE_READONLY || p == PAGE_READWRITE || p == PAGE_WRITECOPY ||
           p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE ||
           p == PAGE_EXECUTE_WRITECOPY;
}

#define E15_REG_CACHE_N 96
struct RegCache {
    uintptr_t base;
    uintptr_t end;
    DWORD prot;
};
static RegCache g_regCache[E15_REG_CACHE_N];
static int g_regCachePos = 0;
static int g_regCacheUsed = 0;

static bool region_ok(uintptr_t addr, size_t n)
{
    if (!addr || !n) return false;
    if (addr + n < addr) return false;

    /* Memoized region cache: VirtualQuery (and any anti-cheat hook on it) is
       the dominant per-read cost. Entity objects live in a handful of heap
       regions, so caching region extents avoids ~1 syscall per read. */
    for (int i = 0; i < g_regCacheUsed; i++) {
        const RegCache& rc = g_regCache[i];
        if (addr >= rc.base && (addr + n) <= rc.end) {
            if (rc.prot & (PAGE_GUARD | PAGE_NOACCESS)) return false;
            return page_readable(rc.prot);
        }
    }

    MEMORY_BASIC_INFORMATION mbi;
    memset(&mbi, 0, sizeof(mbi));
    if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    if (!page_readable(mbi.Protect)) return false;

    RegCache& rc = g_regCache[g_regCachePos];
    rc.base = (uintptr_t)mbi.BaseAddress;
    rc.end = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
    rc.prot = mbi.Protect;
    g_regCachePos = (g_regCachePos + 1) % E15_REG_CACHE_N;
    if (g_regCacheUsed < E15_REG_CACHE_N) g_regCacheUsed++;

    return ((addr + n) <= rc.end);
}

static bool lread(uintptr_t addr, void* out, size_t n)
{
    if (!addr || !out || !n) return false;
    InterlockedIncrement(&g_e15_reads);
    if (!region_ok(addr, n)) return false;
    __try {
        memcpy(out, (const void*)addr, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool lread32(uintptr_t addr, uint32_t* out)
{
    if (!out) return false;
    if ((addr & 3u) != 0u) return false;
    return lread(addr, out, 4);
}

static uint32_t lread32_silent(uintptr_t addr)
{
    uint32_t v = 0;
    if (!lread32(addr, &v)) return 0;
    return v;
}

static bool write_mem(uintptr_t addr, const void* data, size_t n)
{
    if (!addr || !data || !n) return false;
    if (!region_ok(addr, n)) return false;
    DWORD oldProt = 0;
    if (!VirtualProtect((LPVOID)addr, n, PAGE_READWRITE, &oldProt)) return false;
    bool ok = false;
    __try {
        memcpy((void*)addr, data, n);
        ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    DWORD tmp = 0;
    VirtualProtect((LPVOID)addr, n, oldProt, &tmp);
    if (ok) InterlockedIncrement(&g_e15_writes);
    return ok;
}

static bool write_u32(uintptr_t addr, uint32_t v)
{
    if ((addr & 3u) != 0u) return false;
    return write_mem(addr, &v, 4);
}

/* ---------------- module / version / phase / offsets ---------------- */
static uintptr_t g_base = 0;
static uintptr_t g_ev = 0;
static bool g_init_done = false;
static bool g_ver_ok = false;
static int  g_phase = 7;
static int  g_phase_logged = -1;

static uint32_t g_off_model = 0;
static uint32_t g_off_pos = 0;
static uint32_t g_off_flags = 0;
static uint32_t g_off_hp = 0;
static uint32_t g_off_team = 0;
static uint32_t g_off_dead = 0;

static void phase_load(void)
{
    g_phase = 7;
    HANDLE h = CreateFileA("C:\\zula\\phase.txt", GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        char b[32];
        memset(b, 0, sizeof(b));
        DWORD rd = 0;
        if (ReadFile(h, b, sizeof(b) - 1, &rd, NULL) && rd > 0) {
            int v = atoi(b);
            if (v >= 3 && v <= 7) g_phase = v;
        }
        CloseHandle(h);
    }
    if (g_phase_logged != g_phase) {
        g_phase_logged = g_phase;
        e15_log("[E15] phase=%d (3 old A/B, 4 silhouette, 5 gates, 6 dead, 7 full)", g_phase);
    }
}

static uint32_t parse_hex_or_zero(const char* s)
{
    if (!s) return 0;
    while (*s == ' ' || *s == '\t' || *s == '=') s++;
    if (!*s || *s == '\r' || *s == '\n' || *s == '#') return 0;
    char* end = NULL;
    unsigned long v = strtoul(s, &end, 16);
    if (end == s) return 0;
    if (v > 0x4000ul) return 0;
    return (uint32_t)v;
}

static void offsets_load(void)
{
    g_off_model = g_off_pos = g_off_flags = 0;
    g_off_hp = g_off_team = g_off_dead = 0;
    HANDLE h = CreateFileA("C:\\zula\\offsets.ini", GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        char buf[4096];
        memset(buf, 0, sizeof(buf));
        DWORD rd = 0;
        ReadFile(h, buf, sizeof(buf) - 1, &rd, NULL);
        CloseHandle(h);
        buf[sizeof(buf) - 1] = 0;
        char* p = buf;
        while (p && *p) {
            char* line = p;
            char* nl = strchr(p, '\n');
            if (nl) { *nl = 0; p = nl + 1; } else { p = NULL; }
            size_t l = strlen(line);
            while (l && (line[l - 1] == '\r' || line[l - 1] == ' ' || line[l - 1] == '\t')) line[--l] = 0;
            if (!line[0] || line[0] == '#') continue;
            char* eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            const char* val = eq + 1;
            if (!strcmp(line, "modelOff")) g_off_model = parse_hex_or_zero(val);
            else if (!strcmp(line, "posOff")) g_off_pos = parse_hex_or_zero(val);
            else if (!strcmp(line, "flagsOff")) g_off_flags = parse_hex_or_zero(val);
            else if (!strcmp(line, "hpOff")) g_off_hp = parse_hex_or_zero(val);
            else if (!strcmp(line, "teamOff")) g_off_team = parse_hex_or_zero(val);
            else if (!strcmp(line, "deadOff")) g_off_dead = parse_hex_or_zero(val);
        }
    }
    if ((g_off_model & 3u) || g_off_model > 0x1000u) g_off_model = 0;
    if ((g_off_pos & 3u) || g_off_pos > 0x1000u) g_off_pos = 0;
    if ((g_off_flags & 3u) || g_off_flags > 0x1000u) g_off_flags = 0;
    if (g_off_hp > 0x1000u) g_off_hp = 0;
    if (g_off_team > 0x1000u) g_off_team = 0;
    if (g_off_dead > 0x1000u) g_off_dead = 0;
    if (g_off_team && g_off_hp && g_off_team == g_off_hp) {
        e15_log("[E15] teamOff == hpOff -> rejected");
        g_off_team = 0;
    }
    if (!g_off_hp) e15_log("hp yok");
    if (!g_off_team) e15_log("team unresolved");
    e15_log("[E15] offsets model=0x%X pos=0x%X flags=0x%X hp=0x%X team=0x%X dead=0x%X",
            g_off_model, g_off_pos, g_off_flags, g_off_hp, g_off_team, g_off_dead);
}

/* ---------------- indirect-call SEH guards (R6) ---------------- */
enum {
    SEH_ENT_NEXT = 0,
    SEH_V2S,
    SEH_CTRACE,
    SEH_PROC_LOCAL,
    SEH_BONES,
    SEH_BONEPARENT,
    SEH_VEC_BONE,
    SEH_VEC_VERTEX,
    SEH_ENT_VERTICES,
    SEH_ENT_FRAMES,
    SEH_ENT_SKINS,
    SEH_VEC_FOR_ENT,
    SEH_ENT_GETVERTEX,
    SEH_ENT_NEXTVERTEX,
    SEH_VEC_MIN,
    SEH_VEC_MAX,
    SEH_KIND_N
};

static const char* kSehName[SEH_KIND_N] = {
    "ent_next", "vec_to_screen", "c_trace", "proc_local",
    "ent_bones", "ent_boneparent", "vec_for_bone", "vec_for_vertex",
    "ent_vertices", "ent_frames", "ent_skins", "vec_for_ent",
    "ent_getvertex", "ent_nextvertex", "vec_for_min", "vec_for_max"
};
static int  g_seh_consec[SEH_KIND_N];
static bool g_seh_off[SEH_KIND_N];
static volatile LONG g_seh_total = 0;

static void seh_note_fail(int kind)
{
    InterlockedIncrement(&g_seh_total);
    if (kind < 0 || kind >= SEH_KIND_N) return;
    if (g_seh_consec[kind] < 1000) g_seh_consec[kind]++;
    if (g_seh_consec[kind] >= 3 && !g_seh_off[kind]) {
        g_seh_off[kind] = true;
        e15_log("[E15][SEH] %s 3 ardisik istisna -> ozellik devre disi", kSehName[kind]);
    }
}

static void seh_note_ok(int kind)
{
    if (kind >= 0 && kind < SEH_KIND_N) g_seh_consec[kind] = 0;
}

/* function pointers resolved from acknex.dll with evidence RVA check.
   IMPORTANT: Acknex `var` = float (4 bytes). All ent_* / vec_for_* count and
   index args are `var`, returns of ent_vertices/ent_bones/ent_frames/ent_skins
   are `var` (float, in ST0/XMM0 - NOT EAX). Declaring them `int` yields
   garbage (see [E15][VX] probe nv=2829312 / vfv=NaN). */
typedef void*  (__cdecl *pfn_ent_next)(void*);
typedef void   (__cdecl *pfn_vec_to_screen)(float*);
typedef float  (__cdecl *pfn_c_trace)(const float*, const float*, float);
typedef void*  (__cdecl *pfn_proc_local)(void);
typedef float  (__cdecl *pfn_ent_bones)(void*);
typedef float  (__cdecl *pfn_ent_boneparent)(void*, float);
typedef float* (__cdecl *pfn_vec_for_bone)(float*, void*, float);
typedef float* (__cdecl *pfn_vec_for_vertex)(float*, void*, float);
typedef float  (__cdecl *pfn_ent_var)(void*);
typedef float* (__cdecl *pfn_vec_for_ent)(float*, void*);
typedef float* (__cdecl *pfn_ent_getvertex)(void*, float);
typedef float* (__cdecl *pfn_ent_nextvertex)(void*);
typedef float* (__cdecl *pfn_vec_for_min)(float*, void*);
typedef float* (__cdecl *pfn_vec_for_max)(float*, void*);

static pfn_ent_next       g_ent_next = NULL;
static pfn_vec_to_screen  g_vec_to_screen = NULL;
static pfn_c_trace        g_c_trace = NULL;
static pfn_proc_local     g_proc_local = NULL;
static pfn_ent_bones      g_ent_bones = NULL;
static pfn_ent_boneparent g_ent_boneparent = NULL;
static pfn_vec_for_bone   g_vec_for_bone = NULL;
static pfn_vec_for_vertex g_vec_for_vertex = NULL;
static pfn_ent_var        g_ent_vertices = NULL;
static pfn_ent_var        g_ent_frames = NULL;
static pfn_ent_var        g_ent_skins = NULL;
static pfn_vec_for_ent    g_vec_for_ent = NULL;
static pfn_ent_getvertex  g_ent_getvertex = NULL;
static pfn_ent_nextvertex g_ent_nextvertex = NULL;
static pfn_vec_for_min    g_vec_for_min = NULL;
static pfn_vec_for_max    g_vec_for_max = NULL;

struct E15ExpDef { const char* name; unsigned rva; };
static const E15ExpDef k_exp[] = {
    { "ent_next",        0xAE230u },
    { "vec_for_ent",     0xAA750u },
    { "vec_to_screen",   0xAA6B0u },
    { "c_trace",         0xA8920u },
    { "proc_local",      0xACB60u },
    { "ent_bones",       0xAF3C0u },
    { "ent_boneparent",  0xAF430u },
    { "vec_for_bone",    0xAA7D0u },
    { "vec_for_vertex",  0xAA730u },
    { "ent_vertices",    0xAE6C0u },
    { "ent_frames",      0xAF000u },
    { "ent_skins",       0xAF020u },
    { "ent_getvertex",   0xAEB00u },
    { "ent_nextvertex",  0xAEED0u },
    { "vec_for_min",     0xAAD70u },
    { "vec_for_max",     0xAADA0u }
};

static FARPROC exp_resolve(HMODULE hm, const char* name, unsigned rva)
{
    FARPROC fn = GetProcAddress(hm, name);
    if (!fn) {
        e15_log("[E15][EXPORT] %s YOK (beklenen rva=0x%06X)", name, rva);
        return NULL;
    }
    unsigned got = (unsigned)((uintptr_t)fn - (uintptr_t)hm);
    if (got != rva) {
        e15_log("[E15][EXPORT] %s rva mismatch beklenen=0x%06X bulunan=0x%06X -> red",
                name, rva, got);
        return NULL;
    }
    e15_log("[E15][EXPORT] %s OK rva=0x%06X", name, got);
    return fn;
}

static void exports_resolve(HMODULE hm)
{
    g_ent_next       = (pfn_ent_next)exp_resolve(hm, k_exp[0].name, k_exp[0].rva);
    g_vec_for_ent    = (pfn_vec_for_ent)exp_resolve(hm, k_exp[1].name, k_exp[1].rva);
    g_vec_to_screen  = (pfn_vec_to_screen)exp_resolve(hm, k_exp[2].name, k_exp[2].rva);
    g_c_trace        = (pfn_c_trace)exp_resolve(hm, k_exp[3].name, k_exp[3].rva);
    g_proc_local     = (pfn_proc_local)exp_resolve(hm, k_exp[4].name, k_exp[4].rva);
    g_ent_bones      = (pfn_ent_bones)exp_resolve(hm, k_exp[5].name, k_exp[5].rva);
    g_ent_boneparent = (pfn_ent_boneparent)exp_resolve(hm, k_exp[6].name, k_exp[6].rva);
    g_vec_for_bone   = (pfn_vec_for_bone)exp_resolve(hm, k_exp[7].name, k_exp[7].rva);
    g_vec_for_vertex = (pfn_vec_for_vertex)exp_resolve(hm, k_exp[8].name, k_exp[8].rva);
    g_ent_vertices   = (pfn_ent_var)exp_resolve(hm, k_exp[9].name, k_exp[9].rva);
    g_ent_frames     = (pfn_ent_var)exp_resolve(hm, k_exp[10].name, k_exp[10].rva);
    g_ent_skins      = (pfn_ent_var)exp_resolve(hm, k_exp[11].name, k_exp[11].rva);
    g_ent_getvertex  = (pfn_ent_getvertex)exp_resolve(hm, k_exp[12].name, k_exp[12].rva);
    g_ent_nextvertex = (pfn_ent_nextvertex)exp_resolve(hm, k_exp[13].name, k_exp[13].rva);
    g_vec_for_min    = (pfn_vec_for_min)exp_resolve(hm, k_exp[14].name, k_exp[14].rva);
    g_vec_for_max    = (pfn_vec_for_max)exp_resolve(hm, k_exp[15].name, k_exp[15].rva);
    e15_log("[E15][EXPORT] ent_scale YOK (exports.txt: yalniz ent_bonescale)");
}

/* ---------------- guarded indirect calls ---------------- */
static void* safe_ent_next(void* e)
{
    if (!g_ent_next || g_seh_off[SEH_ENT_NEXT]) return NULL;
    InterlockedIncrement(&g_ctr_eng_calls);
    void* r = NULL;
    __try { r = g_ent_next(e); }
    __except (EXCEPTION_EXECUTE_HANDLER) { seh_note_fail(SEH_ENT_NEXT); return NULL; }
    seh_note_ok(SEH_ENT_NEXT);
    return r;
}

static bool safe_vec_to_screen(float v[3])
{
    if (!g_vec_to_screen || g_seh_off[SEH_V2S]) return false;
    InterlockedIncrement(&g_ctr_eng_calls);
    __try { g_vec_to_screen(v); }
    __except (EXCEPTION_EXECUTE_HANDLER) { seh_note_fail(SEH_V2S); return false; }
    seh_note_ok(SEH_V2S);
    if (!isfinite(v[0]) || !isfinite(v[1])) return false;
    return true;
}

static bool safe_ctrace(const float from[3], const float to[3], float mode, float* out)
{
    if (!g_c_trace || g_seh_off[SEH_CTRACE]) return false;
    InterlockedIncrement(&g_ctr_eng_calls);
    float r = 0.f;
    __try { r = g_c_trace(from, to, mode); }
    __except (EXCEPTION_EXECUTE_HANDLER) { seh_note_fail(SEH_CTRACE); return false; }
    seh_note_ok(SEH_CTRACE);
    if (!isfinite(r)) return false;
    if (out) *out = r;
    return true;
}

static void* safe_proc_local(void)
{
    if (!g_proc_local || g_seh_off[SEH_PROC_LOCAL]) return NULL;
    InterlockedIncrement(&g_ctr_eng_calls);
    void* r = NULL;
    __try { r = g_proc_local(); }
    __except (EXCEPTION_EXECUTE_HANDLER) { seh_note_fail(SEH_PROC_LOCAL); return NULL; }
    seh_note_ok(SEH_PROC_LOCAL);
    return r;
}

static int safe_ent_bones(void* ent)
{
    if (!g_ent_bones || g_seh_off[SEH_BONES]) return -1;
    InterlockedIncrement(&g_ctr_eng_calls);
    float r = -1.f;
    __try { r = g_ent_bones(ent); }
    __except (EXCEPTION_EXECUTE_HANDLER) { seh_note_fail(SEH_BONES); return -1; }
    seh_note_ok(SEH_BONES);
    if (!isfinite(r)) return -1;
    return (int)r;
}

static int safe_ent_boneparent(void* ent, int bone)
{
    if (!g_ent_boneparent || g_seh_off[SEH_BONEPARENT]) return 0;
    InterlockedIncrement(&g_ctr_eng_calls);
    float r = 0.f;
    __try { r = g_ent_boneparent(ent, (float)bone); }
    __except (EXCEPTION_EXECUTE_HANDLER) { seh_note_fail(SEH_BONEPARENT); return 0; }
    seh_note_ok(SEH_BONEPARENT);
    if (!isfinite(r)) return 0;
    return (int)r;
}

static bool safe_vec_for_bone(float out[3], void* ent, int bone)
{
    if (!g_vec_for_bone || g_seh_off[SEH_VEC_BONE]) return false;
    InterlockedIncrement(&g_ctr_eng_calls);
    out[0] = out[1] = out[2] = 0.f;
    __try { g_vec_for_bone(out, ent, (float)bone); }
    __except (EXCEPTION_EXECUTE_HANDLER) { seh_note_fail(SEH_VEC_BONE); return false; }
    seh_note_ok(SEH_VEC_BONE);
    return isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]);
}

static bool safe_vec_for_vertex(float out[3], void* ent, int idx)
{
    if (!g_vec_for_vertex || g_seh_off[SEH_VEC_VERTEX]) return false;
    InterlockedIncrement(&g_ctr_eng_calls);
    out[0] = out[1] = out[2] = 0.f;
    __try { g_vec_for_vertex(out, ent, (float)idx); }
    __except (EXCEPTION_EXECUTE_HANDLER) { seh_note_fail(SEH_VEC_VERTEX); return false; }
    seh_note_ok(SEH_VEC_VERTEX);
    return isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]);
}

static int safe_ent_var(pfn_ent_var fn, int kind, void* ent)
{
    if (!fn || g_seh_off[kind]) return -1;
    InterlockedIncrement(&g_ctr_eng_calls);
    float r = -1.f;
    __try { r = fn(ent); }
    __except (EXCEPTION_EXECUTE_HANDLER) { seh_note_fail(kind); return -1; }
    seh_note_ok(kind);
    if (!isfinite(r)) return -1;
    return (int)r;
}

static bool safe_ent_getvertex(float out[3], void* ent, int idx)
{
    if (!g_ent_getvertex || g_seh_off[SEH_ENT_GETVERTEX]) return false;
    InterlockedIncrement(&g_ctr_eng_calls);
    float* r = NULL;
    __try { r = g_ent_getvertex(ent, (float)idx); }
    __except (EXCEPTION_EXECUTE_HANDLER) { seh_note_fail(SEH_ENT_GETVERTEX); return false; }
    seh_note_ok(SEH_ENT_GETVERTEX);
    if (!r) return false;
    __try {
        out[0] = r[0]; out[1] = r[1]; out[2] = r[2];
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]);
}

static bool safe_ent_nextvertex(float out[3], void* ent)
{
    if (!g_ent_nextvertex || g_seh_off[SEH_ENT_NEXTVERTEX]) return false;
    InterlockedIncrement(&g_ctr_eng_calls);
    float* r = NULL;
    __try { r = g_ent_nextvertex(ent); }
    __except (EXCEPTION_EXECUTE_HANDLER) { seh_note_fail(SEH_ENT_NEXTVERTEX); return false; }
    seh_note_ok(SEH_ENT_NEXTVERTEX);
    if (!r) return false;
    __try {
        out[0] = r[0]; out[1] = r[1]; out[2] = r[2];
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]);
}

static bool safe_vec_for_min(float out[3], void* ent)
{
    if (!g_vec_for_min || g_seh_off[SEH_VEC_MIN]) return false;
    InterlockedIncrement(&g_ctr_eng_calls);
    out[0] = out[1] = out[2] = 0.f;
    __try { g_vec_for_min(out, ent); }
    __except (EXCEPTION_EXECUTE_HANDLER) { seh_note_fail(SEH_VEC_MIN); return false; }
    seh_note_ok(SEH_VEC_MIN);
    return isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]);
}

static bool safe_vec_for_max(float out[3], void* ent)
{
    if (!g_vec_for_max || g_seh_off[SEH_VEC_MAX]) return false;
    InterlockedIncrement(&g_ctr_eng_calls);
    out[0] = out[1] = out[2] = 0.f;
    __try { g_vec_for_max(out, ent); }
    __except (EXCEPTION_EXECUTE_HANDLER) { seh_note_fail(SEH_VEC_MAX); return false; }
    seh_note_ok(SEH_VEC_MAX);
    return isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]);
}

/* ---------------- EV / module discovery ---------------- */
static bool view_ptr_ok(uint32_t p)
{
    if (p < 0x10000u || (p & 3u)) return false;
    uint32_t hdr = 0;
    if (!lread32((uintptr_t)p, &hdr)) return false;
    return (hdr >> 24) == E15_CLASS_VIEW;
}

static bool matrix_plausible(const float m[16])
{
    if (!m) return false;
    bool any = false;
    for (int i = 0; i < 16; i++) {
        if (!isfinite(m[i])) return false;
        if (fabsf(m[i]) > 1e9f) return false;
        if (m[i] != 0.f) any = true;
    }
    if (!any) return false;
    if (fabsf(m[15]) < 1e-7f && fabsf(m[7]) < 1e-7f &&
        fabsf(m[11]) < 1e-7f && fabsf(m[3]) < 1e-7f) return false;
    return true;
}

static bool ev_block_valid(uintptr_t ev)
{
    if (!region_ok(ev, E15_EV_SIZE)) return false;
    uint32_t cam = lread32_silent(ev + E15_EV_CAMERA);
    uint32_t mv  = lread32_silent(ev + E15_EV_MATVIEW);
    uint32_t mp  = lread32_silent(ev + E15_EV_MATPROJ);
    uint32_t mvp = lread32_silent(ev + E15_EV_MATVIEWPROJ);
    bool camOk = view_ptr_ok(cam);
    if (!camOk && cam >= 0x10000u && (cam & 3u) == 0u) {
        uint32_t nx = lread32_silent((uintptr_t)cam + 4u);
        camOk = view_ptr_ok(nx);
    }
    if (!camOk) return false;
    float m[16];
    if (!mv || !mp || !mvp) return false;
    if (!lread((uintptr_t)mv, m, sizeof(m)) || !matrix_plausible(m)) return false;
    if (!lread((uintptr_t)mp, m, sizeof(m)) || !matrix_plausible(m)) return false;
    if (!lread((uintptr_t)mvp, m, sizeof(m)) || !matrix_plausible(m)) return false;
    return true;
}

static uintptr_t ev_find_fallback(void)
{
    if (!g_base) return 0;
    IMAGE_DOS_HEADER* dh = (IMAGE_DOS_HEADER*)g_base;
    if (!region_ok((uintptr_t)dh, sizeof(IMAGE_DOS_HEADER))) return 0;
    if (dh->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    uintptr_t ntAddr = g_base + (uintptr_t)(unsigned)dh->e_lfanew;
    if (!region_ok(ntAddr, sizeof(IMAGE_NT_HEADERS32))) return 0;
    IMAGE_NT_HEADERS32* nt = (IMAGE_NT_HEADERS32*)ntAddr;
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    DWORD secRva = nt->OptionalHeader.BaseOfCode;
    (void)secRva;
    IMAGE_SECTION_HEADER* sh = IMAGE_FIRST_SECTION(nt);
    int candidates = 0;
    for (int i = 0; i < (int)nt->FileHeader.NumberOfSections && candidates < 3; i++) {
        if (!region_ok((uintptr_t)&sh[i], sizeof(IMAGE_SECTION_HEADER))) break;
        if (sh[i].SizeOfRawData < E15_EV_SIZE) continue;
        DWORD ch = sh[i].Characteristics;
        if (!(ch & IMAGE_SCN_MEM_WRITE)) continue;
        uintptr_t start = g_base + (uintptr_t)sh[i].VirtualAddress;
        size_t sz = (size_t)sh[i].Misc.VirtualSize;
        if (sz < E15_EV_SIZE) sz = (size_t)sh[i].SizeOfRawData;
        if (!region_ok(start, 16)) continue;
        for (size_t o = 0; o + E15_EV_SIZE <= sz && candidates < 3; o += 4) {
            uintptr_t cand = start + o;
            if (!region_ok(cand, E15_EV_SIZE)) break;
            if (ev_block_valid(cand)) {
                candidates++;
                e15_log("[E15] EV fallback aday=%d addr=0x%llX",
                        candidates, (unsigned long long)cand);
                return cand;
            }
        }
    }
    return 0;
}

static void e15_init_once(void)
{
    if (g_init_done) return;
    HMODULE hm = GetModuleHandleA("acknex.dll");
    if (!hm) {
        static ULONGLONG lastNoMod = 0;
        ULONGLONG now = GetTickCount64();
        if (!lastNoMod || now - lastNoMod > 3000) {
            lastNoMod = now;
            e15_log("[E15] acknex.dll yok - bekleniyor");
        }
        return;
    }
    g_base = (uintptr_t)hm;
    g_ver_ok = cheat_ver_ok();
    phase_load();
    offsets_load();
    exports_resolve(hm);
    uintptr_t evDefault = g_base + E15_EV_RVA;
    if (ev_block_valid(evDefault)) {
        g_ev = evDefault;
        e15_log("[E15] EV OK addr=0x%llX rva=0x%X", (unsigned long long)g_ev, E15_EV_RVA);
    } else {
        e15_log("[E15] EV varsayilan gecersiz -> .data taramasi (max 3)");
        g_ev = ev_find_fallback();
        if (g_ev) e15_log("[E15] EV fallback kabul addr=0x%llX", (unsigned long long)g_ev);
        else e15_log("[E15] EV bulunamadi -> fail-closed");
    }
    if (!g_ver_ok) e15_log("[E15] ver mismatch -> read-only (bayrak yazimi kapali)");
    e15_log("[E15] init base=0x%llX ev=0x%llX ver=%s phase=%d seh=0",
            (unsigned long long)g_base, (unsigned long long)g_ev,
            g_ver_ok ? "OK" : "read-only", g_phase);
    g_init_done = true;
}

/* ---------------- string helpers (ASCII, no allocation) ---------------- */
static bool has_ci(const char* s, const char* sub)
{
    if (!s || !sub || !*sub) return false;
    for (; *s; s++) {
        const char* a = s;
        const char* b = sub;
        while (*a && *b) {
            char ca = *a, cb = *b;
            if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 32);
            if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 32);
            if (ca != cb) break;
            a++; b++;
        }
        if (!*b) return true;
    }
    return false;
}

static bool is_player_model(const char* s)
{
    if (!s || !*s) return false;
    if (has_ci(s, "SIL_")) return false;
    if (!has_ci(s, "CHAR_") && !has_ci(s, "FPS_")) return false;
    if (has_ci(s, "ANIM")) return false;
    if (!has_ci(s, "MESH")) return false;
    if (!has_ci(s, ".MDL")) return false;
    if (has_ci(s, "_HED") || has_ci(s, "_HEAD") || has_ci(s, "_KOL")) return false;
    return true;
}

static bool is_corpse_model_name(const char* s)
{
    if (!s || !*s) return false;
    if (has_ci(s, "_DEAD") || has_ci(s, "DEAD_") || has_ci(s, "CORPSE") ||
        has_ci(s, "CESET") || has_ci(s, "_OLU") || has_ci(s, "OLU_")) return true;
    return false;
}

static bool read_model_name(uint32_t model, char* out, size_t cap)
{
    if (!out || cap < 2) return false;
    out[0] = 0;
    if (model < 0x10000u || (model & 3u)) return false;
    char buf[48];
    memset(buf, 0, sizeof(buf));
    /* file name lives inside the model data struct at +0x10 */
    if (!lread((uintptr_t)model + E15_MODEL_NAME, buf, sizeof(buf))) {
        if (!lread((uintptr_t)model + E15_MODEL_NAME, buf, 24)) return false;
    }
    buf[sizeof(buf) - 1] = 0;
    size_t i = 0;
    for (; i + 1 < cap && buf[i]; i++) {
        unsigned char c = (unsigned char)buf[i];
        if (c < 32 || c > 126) break;
        out[i] = (char)c;
    }
    out[i] = 0;
    return i > 0;
}

/* Model name/classification is static per model pointer: cache once (LRU).
   Removes 2 in-process reads + string classification per entity per frame. */
#define E15_MODEL_CACHE_N 128
struct E15ModelInfo {
    uint32_t model;
    uint32_t stamp;
    char name[48];
    bool nameOk;
    bool isPlayer;
    bool isCorpse;
    bool used;
};
static E15ModelInfo g_modelCache[E15_MODEL_CACHE_N];
static uint32_t g_modelStamp = 0;

static E15ModelInfo* model_cache_get(uint32_t model)
{
    if (model < 0x10000u || (model & 3u)) return NULL;
    E15ModelInfo* freeS = NULL;
    E15ModelInfo* oldest = NULL;
    for (int i = 0; i < E15_MODEL_CACHE_N; i++) {
        E15ModelInfo& mi = g_modelCache[i];
        if (mi.used && mi.model == model) { mi.stamp = ++g_modelStamp; return &mi; }
        if (!mi.used && !freeS) freeS = &mi;
        if (mi.used && (!oldest || mi.stamp < oldest->stamp)) oldest = &mi;
    }
    E15ModelInfo* slot = freeS ? freeS : oldest;
    if (!slot) return NULL;
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->model = model;
    slot->stamp = ++g_modelStamp;
    slot->nameOk = read_model_name(model, slot->name, sizeof(slot->name));
    slot->isPlayer = slot->nameOk && is_player_model(slot->name);
    slot->isCorpse = slot->nameOk && is_corpse_model_name(slot->name);
    return slot;
}

/* ---------------- entity gather ---------------- */
struct E15EntRec {
    uint32_t ptr;
    uint32_t hdr;
    uint32_t cls;
    uint32_t model;
    uint32_t flags;
    bool flagsOk;
    char name[48];
    bool nameOk;
    bool modelOk;
    bool posOk;
    bool zeroPos;
    bool isPlayer;
    bool self;
    int32_t rawPos[3];
    float p[3];            /* projection space: (X, Y_up, Z_horiz) */
    float dist;
    bool hasDist;
    int hp;
    bool hpValid;
    bool hpDead;
    bool deadOff;
    bool teamValid;
    int teamVal;
    int kind;              /* 0 UNK, 1 ENEMY, 2 TEAM */
    float worldH;
    bool silhouetteOk;
    int pathUsed;
};

static E15EntRec g_ent[E15_MAX_ENT];
static int g_entN = 0;
static int g_walkCount = 0;
static bool g_walkRepeat = false;
static uint32_t g_localPtr = 0;
static bool g_localOk = false;
static uint32_t g_localTeam = 0;
static bool g_teamResolved = false;
static int  g_teamConf = 0;
static int  g_teamResScope = 0;
static uint32_t g_camObj = 0;

/* bbox katmani (esp_box.cpp) icin yerel oyuncu + takim bilgisi */
void e15_local_info(uintptr_t* ptr, int* team, int* teamOk)
{
    if (ptr) *ptr = (uintptr_t)g_localPtr;
    /* takim okunamadi -> -1: esp_box filtreyi gecirir (herkes cizilir) */
    if (team) *team = g_teamResolved ? (int)g_localTeam : -1;
    if (teamOk) *teamOk = g_teamResolved ? 1 : 0;
}

static bool validate_entity_ptr(uint32_t p)
{
    if (p < 0x10000u || (p & 3u)) return false;
    uint32_t hdr = 0;
    if (!lread32((uintptr_t)p, &hdr)) return false;
    uint32_t cls = hdr >> 24;
    if (cls != E15_CLASS_ENTITY_A && cls != E15_CLASS_ENTITY_B) return false;
    uint32_t model = 0;
    if (!lread32((uintptr_t)p + E15_ENT_MODEL, &model)) return false;
    if (model < 0x10000u) return false;
    return true;
}

static uint32_t resolve_local_player(void)
{
    uint32_t p = 0;
    void* pl = safe_proc_local();
    if (pl) {
        uint32_t cp = (uint32_t)(uintptr_t)pl;
        if (validate_entity_ptr(cp)) p = cp;
    }
    if (!p && g_ev) {
        uint32_t evp = lread32_silent(g_ev + E15_EV_PLAYER);
        if (validate_entity_ptr(evp)) p = evp;
    }
    if (!p && g_ev) {
        uint32_t me = lread32_silent(g_ev + E15_EV_ME);
        if (validate_entity_ptr(me)) p = me;
    }
    return p;
}

static bool read_entity_pos(uint32_t ptr, float p[3], int32_t rawOut[3], bool* zeroPos)
{
    if (!ptr || !g_off_pos) return false;
    int32_t iv[3] = { 0, 0, 0 };
    if (!lread((uintptr_t)ptr + g_off_pos, iv, sizeof(iv))) return false;
    if (rawOut) memcpy(rawOut, iv, sizeof(iv));
    if (zeroPos) *zeroPos = (iv[0] == 0 && iv[1] == 0 && iv[2] == 0);
    for (int k = 0; k < 3; k++) {
        long long a = iv[k] < 0 ? -(long long)iv[k] : (long long)iv[k];
        if (a >= 0x40000000LL) return false;
    }
    float x = (float)iv[0] / 1024.f;
    float zh = (float)iv[1] / 1024.f;
    float yu = (float)iv[2] / 1024.f;
    if (!isfinite(x) || !isfinite(zh) || !isfinite(yu)) return false;
    p[0] = x;
    p[1] = yu;
    p[2] = zh;
    return true;
}

static uint32_t g_walkPtrs[E15_MAX_ENT];
static int      g_walkPtrN = 0;
static int      g_walkRefresh = 0;

/* Decode one entity window into g_ent[g_entN]. Returns true if appended. */
static bool gather_decode(uint32_t cur, const unsigned char win[E15_WIN],
                          const float cp[3], bool camPosOk)
{
    if (g_entN >= E15_MAX_ENT) return false;
    uint32_t hdr = *(const uint32_t*)(win + 0);
    uint32_t cls = hdr >> 24;

    E15EntRec& e = g_ent[g_entN];
    memset(&e, 0, sizeof(e));
    e.ptr = cur;
    e.hdr = hdr;
    e.cls = cls;
    e.self = (g_localPtr && cur == g_localPtr);

    /* model/character data pointer lives at ENTITY + 0x260 (authoritative) */
    e.model = lread32_silent((uintptr_t)cur + E15_ENT_MODEL);
    e.modelOk = (e.model >= 0x10000u);
    if (e.modelOk) {
        E15ModelInfo* mi = model_cache_get(e.model);
        if (mi) {
            e.nameOk = mi->nameOk;
            memcpy(e.name, mi->name, sizeof(e.name));
            e.isPlayer = mi->isPlayer;
        }
    }

    /* store only player entities: the list is full of weapons (SIL_*),
       suits (SUT_*), smokes and props before the player bodies */
    if (!e.isPlayer) return false;

    if (g_off_flags && (g_off_flags + 4u) <= E15_WIN) {
        e.flags = *(const uint32_t*)(win + g_off_flags);
        e.flagsOk = true;
    } else if (g_off_flags) {
        uint32_t fl = 0;
        if (lread32((uintptr_t)cur + g_off_flags, &fl)) { e.flags = fl; e.flagsOk = true; }
    }

    /* world position: 3 x float at ENTITY + 0x3DC, engine order (X, Z, Y).
       Reorder to (X, Y_up, Z_horiz) exactly like the camera read. */
    {
        float f[3] = { 0, 0, 0 };
        if (lread((uintptr_t)cur + E15_ENT_POS, f, sizeof(f))) {
            float x = f[0], y = f[2], z = f[1];
            if (isfinite(x) && isfinite(y) && isfinite(z)) {
                e.p[0] = x; e.p[1] = y; e.p[2] = z;
                e.zeroPos = (x == 0.f && y == 0.f && z == 0.f);
                e.rawPos[0] = (int32_t)(x * 1024.f);
                e.rawPos[1] = (int32_t)(y * 1024.f);
                e.rawPos[2] = (int32_t)(z * 1024.f);
                e.posOk = true;
            }
        }
    }

    if (g_off_hp && (g_off_hp + 4u) <= E15_WIN) {
        int32_t hv = *(const int32_t*)(win + g_off_hp);
        if (hv >= 0 && hv <= (int)E15_HP_MAX) { e.hp = (int)hv; e.hpValid = true; }
        e.hpDead = e.hpValid && e.hp <= 0;
    } else if (g_off_hp) {
        int32_t hv = 0;
        if (lread((uintptr_t)cur + g_off_hp, &hv, 4)) {
            if (hv >= 0 && hv <= (int)E15_HP_MAX) { e.hp = (int)hv; e.hpValid = true; }
        }
        e.hpDead = e.hpValid && e.hp <= 0;
    }
    if (g_off_dead && (g_off_dead + 4u) <= E15_WIN) {
        e.deadOff = (*(const uint32_t*)(win + g_off_dead) != 0);
    } else if (g_off_dead) {
        e.deadOff = (lread32_silent((uintptr_t)cur + g_off_dead) != 0);
    }

    if (e.posOk && camPosOk) {
        float dx = e.p[0] - cp[0];
        float dy = e.p[1] - cp[2];
        float dz = e.p[2] - cp[1];
        float d = sqrtf(dx * dx + dy * dy + dz * dz);
        if (isfinite(d)) { e.dist = d; e.hasDist = true; }
    }
    g_entN++;
    return true;
}

static void gather_entities(void)
{
    g_entN = 0;
    g_walkCount = 0;
    g_walkRepeat = false;
    g_camObj = 0;

    if (!g_base || !g_ev) return;
    g_camObj = lread32_silent(g_ev + E15_EV_CAMERA);

    /* camera position read ONCE per gather (not per entity) */
    float cp[3] = { 0, 0, 0 };
    bool camPosOk = false;
    if (g_camObj && lread((uintptr_t)(g_base + E15_CAMPOS_RVA), cp, sizeof(cp))) {
        camPosOk = isfinite(cp[0]) && isfinite(cp[1]) && isfinite(cp[2]);
    }

    uint32_t head = lread32_silent(g_base + E15_LIST_RVA);
    if (!head) { g_walkPtrN = 0; g_walkRefresh = 0; g_localOk = false; g_localPtr = 0; return; }
    uint32_t hmin = lread32_silent(g_base + E15_HEAPMIN_RVA);
    uint32_t hmax = lread32_silent(g_base + E15_HEAPMAX_RVA);
    bool useArena = (hmin && hmax && hmin < hmax);

    const bool refresh = (g_walkRefresh <= 0);

    if (refresh) {
        /* local player resolution + full list walk only once per cadence */
        g_localPtr = resolve_local_player();
        g_localOk = (g_localPtr != 0);
        g_walkPtrN = 0;

        uint32_t cur = head;
        uint32_t last[E15_REPEAT_WIN];
        memset(last, 0, sizeof(last));
        int lastN = 0;

        while (cur && g_walkCount < E15_MAX_WALK) {
            if (cur < 0x10000u || (cur & 3u)) break;
            for (int i = 0; i < E15_REPEAT_WIN; i++) {
                if (last[i] == cur) { g_walkRepeat = true; break; }
            }
            if (g_walkRepeat) {
                e15_log("[E15] walk STOP repeat ptr=0x%08X at step=%d", cur, g_walkCount);
                break;
            }
            last[lastN % E15_REPEAT_WIN] = cur;
            lastN++;
            g_walkCount++;

            unsigned char win[E15_WIN];
            if (lread((uintptr_t)cur, win, sizeof(win))) {
                uint32_t cls = (*(const uint32_t*)(win + 0)) >> 24;
                bool classOk = (cls == E15_CLASS_ENTITY_A || cls == E15_CLASS_ENTITY_B);
                bool inArena = !useArena || (cur >= hmin && cur < hmax);
                if (inArena && classOk) {
                    if (gather_decode(cur, win, cp, camPosOk)) {
                        if (g_walkPtrN < E15_MAX_ENT) g_walkPtrs[g_walkPtrN++] = cur;
                    }
                }
            }

            /* ent_next is the authoritative next pointer: it returns only
               active entity nodes (class 0x04/0x05). Raw +0x04 is NOT a
               reliable substitute for E15's list (it yielded non-mesh nodes). */
            uint32_t nxt = 0;
            void* np = safe_ent_next((void*)(uintptr_t)cur);
            if (np) nxt = (uint32_t)(uintptr_t)np;
            else if (!g_ent_next || g_seh_off[SEH_ENT_NEXT]) {
                nxt = lread32_silent((uintptr_t)cur + 4u);
            }
            if (!nxt || nxt == cur) break;
            cur = nxt;
        }

        /* S2 fix: if proc_local/me/player all failed, the local player is the
           player entity nearest to the camera position (self stands at the
           camera). Only runs when the three authoritative paths failed. */
        if (!g_localPtr && camPosOk && g_entN > 0) {
            float bestD2 = 1.e30f;
            int best = -1;
            for (int i = 0; i < g_entN; i++) {
                E15EntRec& e = g_ent[i];
                if (!e.isPlayer || !e.posOk || e.zeroPos) continue;
                float dx = e.p[0] - cp[0];
                float dy = e.p[1] - cp[2];
                float dz = e.p[2] - cp[1];
                float d2 = dx * dx + dy * dy + dz * dz;
                if (isfinite(d2) && d2 < bestD2) { bestD2 = d2; best = i; }
            }
            if (best >= 0) {
                g_localPtr = g_ent[best].ptr;
                g_localOk = true;
                e15_log("[E15] local fallback: kameraya en yakin oyuncu ptr=0x%08X (d2=%.0f)",
                        (unsigned)g_localPtr, bestD2);
            }
        }
        if (g_localPtr) {
            for (int i = 0; i < g_entN; i++)
                g_ent[i].self = (g_ent[i].ptr == g_localPtr);
        }
        g_walkRefresh = E15_LIST_REFRESH;
    } else {
        /* cached list: refresh per-entity fields (position/hp/flags) but not
           the walk structure (no ent_next engine calls this frame). */
        --g_walkRefresh;
        for (int i = 0; i < g_walkPtrN && g_entN < E15_MAX_ENT; i++) {
            uint32_t cur = g_walkPtrs[i];
            if (cur < 0x10000u || (cur & 3u)) continue;
            bool inArena = !useArena || (cur >= hmin && cur < hmax);
            if (!inArena) continue;
            unsigned char win[E15_WIN];
            if (!lread((uintptr_t)cur, win, sizeof(win))) continue;
            uint32_t cls = (*(const uint32_t*)(win + 0)) >> 24;
            if (cls != E15_CLASS_ENTITY_A && cls != E15_CLASS_ENTITY_B) continue;
            gather_decode(cur, win, cp, camPosOk);
        }
    }
}

/* ---------------- team resolution ---------------- */
static void team_update(void)
{
    bool ok = false;
    int confOld = g_teamConf;
    bool resolvedOld = g_teamResolved;
    if (g_off_team && g_localOk) {
        unsigned char localTeam = 0;
        if (lread((uintptr_t)g_localPtr + g_off_team, &localTeam, 1) && localTeam <= 32) {
            g_localTeam = localTeam;
            int valid = 0, same = 0, diff = 0;
            for (int i = 0; i < g_entN; i++) {
                E15EntRec& e = g_ent[i];
                e.teamValid = false;
                e.kind = 0;
                if (!e.isPlayer || e.self || !e.modelOk) continue;
                unsigned char tv = 0;
                if (!lread((uintptr_t)e.ptr + g_off_team, &tv, 1)) continue;
                if (tv > 32) continue;
                e.teamValid = true;
                e.teamVal = (int)tv;
                valid++;
                if (tv == localTeam) same++; else diff++;
            }
            if (valid >= 1 && (same + diff) == valid) {
                if (g_teamConf < 10) g_teamConf++;
                ok = (g_teamConf >= 2);
            } else {
                if (g_teamConf > 0) g_teamConf -= 2;
                if (g_teamConf < 0) g_teamConf = 0;
            }
        } else {
            g_teamConf = 0;
        }
    } else {
        g_teamConf = 0;
    }
    g_teamResolved = ok;
    if (g_teamResolved) {
        for (int i = 0; i < g_entN; i++) {
            E15EntRec& e = g_ent[i];
            if (e.isPlayer && !e.self && e.teamValid)
                e.kind = (e.teamVal == (int)g_localTeam) ? 2 : 1;
        }
    }
    if (g_teamResolved != resolvedOld) {
        if (g_teamResolved) e15_log("[E15] team resolved conf=%d", g_teamConf);
        else e15_log("team unresolved (conf=%d) -> filtre kapali, gri", g_teamConf);
    }
    if (!g_teamResolved) {
        ULONGLONG now = GetTickCount64();
        static ULONGLONG lastU = 0;
        if (!lastU || now - lastU > 5000) {
            lastU = now;
            (void)confOld;
            e15_log("team unresolved");
        }
        for (int i = 0; i < g_entN; i++) {
            g_ent[i].teamValid = false;
            g_ent[i].kind = 0;
        }
    }
}

/* ---------------- matrix + projection ---------------- */
static bool read_mat_viewproj(float m[16])
{
    if (!g_ev) return false;
    uint32_t ptr = lread32_silent(g_ev + E15_EV_MATVIEWPROJ);
    if (!ptr || (ptr & 3u) || ptr < 0x10000u) return false; /* misalignment */
    float tmp[16];
    memset(tmp, 0, sizeof(tmp));
    if (!lread((uintptr_t)ptr, tmp, sizeof(tmp))) return false;
    if (!matrix_plausible(tmp)) return false;
    static uint32_t lastPtr = 0;
    static float lastM[16];
    static int sameCount = 0;
    static bool staleLogged = false;
    if (ptr == lastPtr && memcmp(tmp, lastM, sizeof(tmp)) == 0) {
        if (sameCount < 100000) sameCount++;
    } else {
        sameCount = 0;
        staleLogged = false;
    }
    lastPtr = ptr;
    memcpy(lastM, tmp, sizeof(tmp));
    if (sameCount > 900) {
        if (!staleLogged) { staleLogged = true; e15_log("[E15] matViewProj stale -> frame skip"); }
        return false;
    }
    memcpy(m, tmp, sizeof(tmp));
    return true;
}

static bool project_manual(const float m[16], const float p[3],
                           float vx, float vy, float vw, float vh,
                           float* outX, float* outY)
{
    if (!m || !p || !outX || !outY) return false;
    if (!(vw > 1.f) || !(vh > 1.f)) return false;
    float v[4] = { p[0], p[1], p[2], 1.f };
    float c[4];
    for (int j = 0; j < 4; j++) {
        float s = 0.f;
        for (int i = 0; i < 4; i++) s += v[i] * m[i * 4 + j];
        c[j] = s;
    }
    if (!isfinite(c[0]) || !isfinite(c[1]) || !isfinite(c[2]) || !isfinite(c[3]))
        return false;
    if (c[3] <= 0.001f) return false;
    float nx = c[0] / c[3];
    float ny = c[1] / c[3];
    if (!isfinite(nx) || !isfinite(ny)) return false;
    if (fabsf(nx) > 4.f || fabsf(ny) > 4.f) return false;
    float sx = vx + (nx * 0.5f + 0.5f) * vw;
    float sy = vy + (1.f - (ny * 0.5f + 0.5f)) * vh;
    if (!isfinite(sx) || !isfinite(sy)) return false;
    if (sx < -1.e5f || sx > 1.e5f || sy < -1.e5f || sy > 1.e5f) return false;
    *outX = sx;
    *outY = sy;
    return true;
}

static int g_v2s_state = 0; /* 0 manual, 1 matched within 2px */
static float g_v2s_last_diff = 0.f;

static void compare_vec_to_screen(const float m[16], const float pts[3][3],
                                  float vx, float vy, float vw, float vh)
{
    if (!g_vec_to_screen || g_seh_off[SEH_V2S]) return;
    float maxDiff = 0.f;
    bool any = false;
    for (int k = 0; k < 3; k++) {
        float mx = 0.f, my = 0.f;
        if (!project_manual(m, pts[k], vx, vy, vw, vh, &mx, &my)) continue;
        float v3[3] = { pts[k][0], pts[k][2], pts[k][1] }; /* proj -> engine */
        if (!safe_vec_to_screen(v3)) return;
        float dx = v3[0] - mx;
        float dy = v3[1] - my;
        float d = sqrtf(dx * dx + dy * dy);
        if (!isfinite(d)) return;
        if (d > maxDiff) maxDiff = d;
        any = true;
    }
    if (!any) return;
    g_v2s_last_diff = maxDiff;
    if (maxDiff > 2.f) {
        if (g_v2s_state != 1) {
            g_v2s_state = 1;
            e15_log("[E15] vec_to_screen diff=%.2fpx > 2 -> manuel projeksiyon", maxDiff);
        }
    } else {
        if (g_v2s_state != 2) {
            g_v2s_state = 2;
            e15_log("[E15] vec_to_screen diff=%.2fpx <= 2 (manuel dogrulandi)", maxDiff);
        }
    }
}

/* ---------------- model base LRU + global median ---------------- */
struct E15BaseEnt {
    uint32_t model;
    uint32_t stamp;
    float h[15];
    int n;
    float median;
    bool used;
};
static E15BaseEnt g_baseEnt[E15_BASE_N];
static uint32_t g_baseStamp = 0;

static void sortf(float* a, int n)
{
    for (int i = 1; i < n; i++) {
        float v = a[i];
        int j = i - 1;
        while (j >= 0 && a[j] > v) { a[j + 1] = a[j]; j--; }
        a[j + 1] = v;
    }
}

static float median_copy(const float* src, int n)
{
    if (!src || n <= 0) return 0.f;
    float tmp[128];
    if (n > 128) n = 128;
    memcpy(tmp, src, (size_t)n * sizeof(float));
    sortf(tmp, n);
    if (n & 1) return tmp[n / 2];
    return (tmp[n / 2 - 1] + tmp[n / 2]) * 0.5f;
}

static E15BaseEnt* base_find(uint32_t model, bool create)
{
    if (!model) return NULL;
    E15BaseEnt* oldest = NULL;
    for (int i = 0; i < E15_BASE_N; i++) {
        if (g_baseEnt[i].used && g_baseEnt[i].model == model) {
            g_baseEnt[i].stamp = ++g_baseStamp;
            return &g_baseEnt[i];
        }
        if (!g_baseEnt[i].used && !oldest) oldest = &g_baseEnt[i];
    }
    if (!create) return NULL;
    E15BaseEnt* slot = oldest;
    if (!slot) {
        slot = &g_baseEnt[0];
        for (int i = 1; i < E15_BASE_N; i++)
            if (g_baseEnt[i].stamp < slot->stamp) slot = &g_baseEnt[i];
    }
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->model = model;
    slot->stamp = ++g_baseStamp;
    return slot;
}

static void base_add(E15BaseEnt* b, float h)
{
    if (!b || !(h > 0.f) || !isfinite(h)) return;
    if (b->n < 15) b->h[b->n++] = h;
    else {
        /* sliding window: shift left */
        for (int i = 1; i < 15; i++) b->h[i - 1] = b->h[i];
        b->h[14] = h;
    }
    b->median = median_copy(b->h, b->n);
}

static float base_expected(uint32_t model, float globalMed)
{
    E15BaseEnt* b = base_find(model, false);
    if (b && b->n >= 15 && b->median > 0.f) return b->median;
    return globalMed;
}

/* ---------------- silhouette collection ---------------- */
#define E15_PATH_UNKNOWN 0
#define E15_PATH_VERTEX  1
#define E15_PATH_BONE    2
#define E15_PATH_FAIL    3

struct E15Pts {
    float sx[E15_PROBE_MAX];
    float sy[E15_PROBE_MAX];
    float wp[E15_PROBE_MAX][3];
    int n;
    int rejN;
    int rejIdx[5];
    int rejKind[5];
    int boneRej[5];
    int boneRejN;
    float rawWorldH;
};
static E15Pts g_ptsBuf;
static int g_lodProbeCap = 64;

/* D2.5 adaptive budget: halve sample count if a frame exceeds 4000 us,
   restore after 3 consecutive low frames. Base sample floor is 6. */
static float g_adaptMult = 1.0f;
static int   g_adaptLow = 0;

/* D2.2: vertex positions are static per model pointer. Cache model-local
   silhouette vertices (relative to entity origin, in wp order x, z_horiz,
   y_up) once per model (64-way LRU). Later frames only translate + project,
   no ent_getvertex / vec_for_vertex engine calls. */
#define E15_VERT_CACHE_N 64
struct E15VertCache {
    uint32_t model;
    uint32_t stamp;
    int n;
    float local[E15_PROBE_MAX][3];
    bool used;
    bool valid;
};
static E15VertCache g_vertCache[E15_VERT_CACHE_N];
static uint32_t g_vertStamp = 0;

static E15VertCache* vert_cache_find(uint32_t model)
{
    if (model < 0x10000u || (model & 3u)) return NULL;
    E15VertCache* freeS = NULL;
    E15VertCache* oldest = NULL;
    for (int i = 0; i < E15_VERT_CACHE_N; i++) {
        E15VertCache& vc = g_vertCache[i];
        if (vc.used && vc.model == model) { vc.stamp = ++g_vertStamp; return &vc; }
        if (!vc.used && !freeS) freeS = &vc;
        if (vc.used && (!oldest || vc.stamp < oldest->stamp)) oldest = &vc;
    }
    E15VertCache* slot = freeS ? freeS : oldest;
    if (!slot) return NULL;
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->model = model;
    slot->stamp = ++g_vertStamp;
    return slot;
}

static void pts_note_bone_rej(E15Pts* pts, int idx, int reason)
{
    if (!pts || pts->boneRejN >= 5) return;
    /* encode index in high 12 bits, reason in low bits for logging */
    pts->boneRej[pts->boneRejN++] = (idx & 0xFFF) | ((reason & 0xF) << 12);
}

static void pts_add(E15Pts* pts, float x, float y, float z)
{
    if (!pts || pts->n >= E15_PROBE_MAX) return;
    if (!isfinite(x) || !isfinite(y) || !isfinite(z)) return;
    int i = pts->n++;
    pts->wp[i][0] = x;
    pts->wp[i][1] = y;
    pts->wp[i][2] = z;
}

static void pts_world_bounds(const E15Pts* pts, float* minY, float* maxY,
                             float anchor[3])
{
    float xs[E15_PROBE_MAX], ys[E15_PROBE_MAX], zs[E15_PROBE_MAX];
    int n = pts ? pts->n : 0;
    if (n > E15_PROBE_MAX) n = E15_PROBE_MAX;
    float lo = 1.e30f, hi = -1.e30f;
    for (int i = 0; i < n; i++) {
        xs[i] = pts->wp[i][0];
        ys[i] = pts->wp[i][1];
        zs[i] = pts->wp[i][2];
        if (pts->wp[i][1] < lo) lo = pts->wp[i][1];
        if (pts->wp[i][1] > hi) hi = pts->wp[i][1];
    }
    if (minY) *minY = (n ? lo : 0.f);
    if (maxY) *maxY = (n ? hi : 0.f);
    if (anchor) {
        anchor[0] = median_copy(xs, n);
        anchor[1] = median_copy(ys, n);
        anchor[2] = median_copy(zs, n);
    }
}

static int pts_radius_filter(E15Pts* pts, float expectedH, const E15EntRec& e)
{
    if (!pts || pts->n < 4) return 0;
    float anchor[3] = { 0, 0, 0 };
    float lo = 0.f, hi = 0.f;
    pts_world_bounds(pts, &lo, &hi, anchor);
    float rawH = hi - lo;
    pts->rawWorldH = rawH;
    float eh = expectedH;
    if (!(eh > 0.f) || !isfinite(eh)) eh = rawH;
    float rad = eh * 0.75f;
    if (!(rad > 0.01f) || !isfinite(rad)) return 0;
    int out = 0;
    int rej = 0;
    for (int i = 0; i < pts->n; i++) {
        float dx = pts->wp[i][0] - anchor[0];
        float dy = pts->wp[i][1] - anchor[1];
        float dz = pts->wp[i][2] - anchor[2];
        float d = sqrtf(dx * dx + dy * dy + dz * dz);
        if (!isfinite(d) || d > rad) {
            if (rej < 5) {
                pts->rejKind[rej] = e.isPlayer ? 1 : 0;
                pts->rejIdx[rej] = i;
                rej++;
            }
            continue;
        }
        if (out != i) {
            memcpy(pts->wp[out], pts->wp[i], sizeof(pts->wp[i]));
        }
        out++;
    }
    pts->rejN = rej;
    pts->n = out;
    return out;
}

static int collect_silhouette_vertex(E15EntRec& e, E15Pts* pts)
{
    pts->n = 0;
    int cap = g_lodProbeCap;
    if (cap < 4) cap = 4;
    if (cap > E15_PROBE_MAX) cap = E15_PROBE_MAX;
    int nv = safe_ent_var(g_ent_vertices, SEH_ENT_VERTICES, (void*)(uintptr_t)e.ptr);

    /* rate-limited geometric diagnostic: which vertex accessor actually works */
    {
        static ULONGLONG lastVD = 0;
        ULONGLONG now = GetTickCount64();
        if (!lastVD || now - lastVD >= 3000) {
            lastVD = now;
            float vv[3] = { 0, 0, 0 }, gv[3] = { 0, 0, 0 }, nw[3] = { 0, 0, 0 };
            bool vok = safe_vec_for_vertex(vv, (void*)(uintptr_t)e.ptr, 1);
            bool gok = safe_ent_getvertex(gv, (void*)(uintptr_t)e.ptr, 1);
            bool nok = safe_ent_nextvertex(nw, (void*)(uintptr_t)e.ptr);
            e15_log("[E15][VX] ptr=0x%08X nv=%d vfv=(%.1f,%.1f,%.1f,%d) egv=(%.1f,%.1f,%.1f,%d) env=(%.1f,%.1f,%.1f,%d) model=%s",
                    (unsigned)e.ptr, nv, vv[0], vv[1], vv[2], vok ? 1 : 0,
                    gv[0], gv[1], gv[2], gok ? 1 : 0,
                    nw[0], nw[1], nw[2], nok ? 1 : 0,
                    e.nameOk ? e.name : "?");
        }
    }

    /* S4a fix 3: the legacy vec_for_vertex collection was REMOVED. It is
       established broken (NaN or finite garbage values), and those garbage
       points fed the MAD rect -> boxes floating in air at wrong sizes, plus
       gate rejections -> missing boxes. Mesh vertex collection now returns 0
       so measure falls through to the AABB / position+height box paths. */
    (void)nv;
    return pts->n;
}

static int collect_silhouette_bone(E15EntRec& e, E15Pts* pts)
{
    pts->n = 0;
    int cap = g_lodProbeCap;
    if (cap < 4) cap = 4;
    if (cap > E15_PROBE_MAX) cap = E15_PROBE_MAX;
    int nb = safe_ent_bones((void*)(uintptr_t)e.ptr);
    if (nb < 2 || nb > 512) return 0;
    int lim = nb > cap ? cap : nb;
    if (lim > 64) lim = 64;
    for (int i = 1; i <= lim && pts->n < cap; i++) {
        int par = safe_ent_boneparent((void*)(uintptr_t)e.ptr, i);
        /* whitelist: root (par==0) or connected bone; blacklist root-only if junk */
        if (par < 0 || par > nb) { pts_note_bone_rej(pts, i, 1); continue; }
        float w[3] = { 0, 0, 0 };
        if (!safe_vec_for_bone(w, (void*)(uintptr_t)e.ptr, i)) { pts_note_bone_rej(pts, i, 2); continue; }
        if (w[0] == 0.f && w[1] == 0.f && w[2] == 0.f) { pts_note_bone_rej(pts, i, 3); continue; }
        pts_add(pts, w[0], w[2], w[1]);
    }
    return pts->n;
}

static int cmp_float_ptr(const void* a, const void* b)
{
    float fa = *(const float*)a, fb = *(const float*)b;
    return (fa < fb) ? -1 : (fa > fb ? 1 : 0);
}

static bool robust_rect_mad(const E15Pts* pts, float rect[4])
{
    if (!pts || pts->n < 4 || !rect) return false;
    float xs[E15_PROBE_MAX], ys[E15_PROBE_MAX];
    float devx[E15_PROBE_MAX], devy[E15_PROBE_MAX];
    int n = pts->n;
    for (int i = 0; i < n; i++) { xs[i] = pts->sx[i]; ys[i] = pts->sy[i]; }
    float medx = median_copy(xs, n);
    float medy = median_copy(ys, n);
    for (int i = 0; i < n; i++) {
        devx[i] = fabsf(xs[i] - medx);
        devy[i] = fabsf(ys[i] - medy);
    }
    float madx = median_copy(devx, n);
    float mady = median_copy(devy, n);
    if (madx <= 0.0001f || mady <= 0.0001f) {
        /* MAD == 0: 5% trim */
        int k = n * 5 / 100;
        if (k < 0) k = 0;
        if (n - 2 * k < 1) k = 0;
        float sx[E15_PROBE_MAX], sy[E15_PROBE_MAX];
        for (int i = 0; i < n; i++) { sx[i] = xs[i]; sy[i] = ys[i]; }
        sortf(sx, n);
        sortf(sy, n);
        if (n - 2 * k < 1) return false;
        rect[0] = sx[k];
        rect[2] = sx[n - 1 - k];
        rect[1] = sy[k];
        rect[3] = sy[n - 1 - k];
        return (rect[2] > rect[0] && rect[3] > rect[1]);
    }
    float limx = 2.5f * madx;
    float limy = 2.5f * mady;
    float minx = 1.e30f, miny = 1.e30f, maxx = -1.e30f, maxy = -1.e30f;
    int keep = 0;
    for (int i = 0; i < n; i++) {
        if (fabsf(xs[i] - medx) > limx || fabsf(ys[i] - medy) > limy) continue;
        if (xs[i] < minx) minx = xs[i];
        if (xs[i] > maxx) maxx = xs[i];
        if (ys[i] < miny) miny = ys[i];
        if (ys[i] > maxy) maxy = ys[i];
        keep++;
    }
    if (keep < 4) return false;
    rect[0] = minx; rect[1] = miny; rect[2] = maxx; rect[3] = maxy;
    return (rect[2] > rect[0] && rect[3] > rect[1]);
}

/* ============================================================
   PART 3: trackers, gates, death latch, drawing, flags, aim
   ============================================================ */

enum {
    E15_ST_ALIVE = 0,
    E15_ST_DYING = 1,
    E15_ST_DEAD = 2,
    E15_ST_RESPAWNING = 3
};

struct E15Trk {
    uint32_t ptr;
    bool used;
    uint32_t stamp;
    uint32_t lastFrame;
    ULONGLONG lastSeen;
    int state;
    ULONGLONG stateSince;
    int respFrames;
    int fadeCleared;
    uint32_t model;
    bool hasRaw;
    int32_t rawPos[3];
    uint32_t rawModel;
    int stillFrames;
    bool hasSpawn;
    uint32_t spawnModel;
    float spawnP[3];
    int32_t spawnRaw[3];
    bool hasLastP;
    float lastP[3];
    bool hasDeathP;
    float deathP[3];
    float hRing[16];
    int hRingN;
    int hRingPos;
    float lastH;
    float lastWorldH;
    bool hasRect;
    float lastGood[4];
    bool hasSmooth;
    float smooth[4];
    int missFrames;
    int rejectStreak;
    int forced;
    int s3Streak;
    int s4Streak;
    int lodBucket;
    int lodAvgFrames;
    int vis;
    int lastGateMask;
    int lastLoggedGate;
    bool lastS1, lastS2, lastS3, lastS4;
    bool everDrawn;
    ULONGLONG lastDbgLog;
    bool dbgLogged;
};

static E15Trk g_trk[E15_MAX_TRK];
static uint32_t g_trkStamp = 0;
static uint32_t g_frameNo = 0;
static ULONGLONG g_nowMs = 0;
static float g_camEsp[3];
static bool g_camOk = false;
/* box anchor: where the entity position sits on the body. Calibrated from
   the local player: camera height above own position equals the eye height
   above that anchor point (standing player ~1.65 m). 0 = feet, 1 = center,
   2 = head. Default feet until proven otherwise. */
static float g_anchorMax = 0.f;
static int   g_anchorMode = 0;
static ULONGLONG g_anchorLogT = 0;
static ULONGLONG g_lastV2sCheck = 0;
static bool g_devResetFlag = false;

static float e15_clampf(float v, float lo, float hi)
{
    if (!isfinite(v)) return lo;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float e15_dist3(const float a[3], const float b[3])
{
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

static uint32_t g_baseStampCounter = 0;

static E15Trk* trk_find(uint32_t ptr, bool create)
{
    if (!ptr) return NULL;
    E15Trk* freeSlot = NULL;
    E15Trk* oldest = NULL;
    for (int i = 0; i < E15_MAX_TRK; i++) {
        E15Trk& t = g_trk[i];
        if (t.used && t.ptr == ptr) {
            t.stamp = ++g_trkStamp;
            return &t;
        }
        if (!t.used && !freeSlot) freeSlot = &t;
        if (t.used && (!oldest || t.stamp < oldest->stamp)) oldest = &t;
    }
    if (!create) return NULL;
    E15Trk* slot = freeSlot ? freeSlot : oldest;
    if (!slot) return NULL;
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->ptr = ptr;
    slot->state = E15_ST_ALIVE;
    slot->stateSince = g_nowMs;
    slot->stamp = ++g_trkStamp;
    slot->lodBucket = -1;
    slot->lastGateMask = 0;
    return slot;
}

static float trk_height_median(E15Trk* t)
{
    if (!t || t->hRingN <= 0) return 0.f;
    float tmp[16];
    int n = t->hRingN;
    if (n > 16) n = 16;
    for (int i = 0; i < n; i++) tmp[i] = t->hRing[i];
    sortf(tmp, n);
    if (n & 1) return tmp[n / 2];
    return (tmp[n / 2 - 1] + tmp[n / 2]) * 0.5f;
}

static void trk_push_height(E15Trk* t, float h)
{
    if (!t || !(h > 0.f) || !isfinite(h)) return;
    t->hRing[t->hRingPos & 15] = h;
    t->hRingPos++;
    if (t->hRingN < 16) t->hRingN++;
    t->lastH = h;
}

static void trk_note_transition(E15Trk* t, const E15EntRec& e, int newState)
{
    if (!t || t->state == newState) return;
    int old = t->state;
    t->state = newState;
    t->stateSince = g_nowMs;
    if (newState == E15_ST_DYING) {
        t->hasDeathP = true;
        t->deathP[0] = e.p[0]; t->deathP[1] = e.p[1]; t->deathP[2] = e.p[2];
    }
    if (newState == E15_ST_DEAD) t->fadeCleared = 0;
    if (newState == E15_ST_RESPAWNING) t->respFrames = 0;
    if (newState == E15_ST_ALIVE && old == E15_ST_RESPAWNING) {
        t->hasSpawn = true;
        t->spawnModel = e.model;
        memcpy(t->spawnP, e.p, sizeof(t->spawnP));
        memcpy(t->spawnRaw, e.rawPos, sizeof(t->spawnRaw));
        t->stillFrames = 0;
        t->s3Streak = 0;
        t->s4Streak = 0;
        t->hRingN = 0; t->hRingPos = 0;
        t->hasRect = false;
        t->hasSmooth = false;
        t->rejectStreak = 0;
        t->missFrames = 0;
    }
    e15_log("[E15][STATE] ptr=0x%08X %d->%d model=%s",
            (unsigned)t->ptr, old, newState, e.nameOk ? e.name : "?");
}

static void trk_update_state(E15Trk* t, E15EntRec& e)
{
    if (!t) return;
    /* geometry frozen tracker (S4) */
    bool sameGeom = false;
    if (t->hasRaw && t->rawModel == e.model &&
        t->rawPos[0] == e.rawPos[0] && t->rawPos[1] == e.rawPos[1] &&
        t->rawPos[2] == e.rawPos[2]) {
        sameGeom = true;
    }
    if (!t->hasRaw) {
        t->hasRaw = true;
        t->rawModel = e.model;
        memcpy(t->rawPos, e.rawPos, sizeof(t->rawPos));
        t->stillFrames = 0;
    } else if (sameGeom) {
        if (t->stillFrames < 100000) t->stillFrames++;
    } else {
        t->rawModel = e.model;
        memcpy(t->rawPos, e.rawPos, sizeof(t->rawPos));
        t->stillFrames = 0;
    }
    if (!t->hasSpawn) {
        t->hasSpawn = true;
        t->spawnModel = e.model;
        memcpy(t->spawnP, e.p, sizeof(t->spawnP));
        memcpy(t->spawnRaw, e.rawPos, sizeof(t->spawnRaw));
    }

    bool S1 = (e.hpValid && e.hp <= 0);              /* hp signal */
    bool S2 = e.deadOff;                             /* dead offset */
    bool S3 = e.nameOk && is_corpse_model_name(e.name); /* corpse model name */
    float hmed = trk_height_median(t);
    bool S4 = (t->stillFrames >= 20 && t->hasRect && hmed > 0.f &&
               t->lastH > 0.f && t->lastH < hmed * 0.45f);
    t->lastS1 = S1; t->lastS2 = S2; t->lastS3 = S3; t->lastS4 = S4;

    if (S3) { if (t->s3Streak < 1000) t->s3Streak++; } else t->s3Streak = 0;
    if (S4) { if (t->s4Streak < 1000) t->s4Streak++; } else t->s4Streak = 0;

    if (g_phase < 6) {
        /* phases 3-5: no death latch state machine */
        if (t->hasLastP) memcpy(t->lastP, e.p, sizeof(t->lastP));
        else { t->hasLastP = true; memcpy(t->lastP, e.p, sizeof(t->lastP)); }
        return;
    }

    bool crust = S3 || S4;
    bool deadSignal = S1 || S2 || ((t->s3Streak >= 2 || t->s4Streak >= 2));
    switch (t->state) {
    case E15_ST_ALIVE:
        if (deadSignal) trk_note_transition(t, e, E15_ST_DYING);
        break;
    case E15_ST_DYING:
        if (g_nowMs - t->stateSince >= 150) {
            trk_note_transition(t, e, E15_ST_DEAD);
        }
        break;
    case E15_ST_DEAD: {
        float jump = 0.f;
        if (t->hasDeathP) jump = e15_dist3(e.p, t->deathP);
        float toSpawn = t->hasSpawn ? e15_dist3(e.p, t->spawnP) : 0.f;
        bool nearSpawn = (t->hasSpawn && toSpawn < 100.f);
        bool sigChanged = (e.model != t->spawnModel);
        if (!sigChanged && t->hasSpawn && e.posOk) {
            /* spawn position signature changed: far from stored spawn while hp recovered */
            if (toSpawn > 50.f) sigChanged = true;
        }
        bool hpOk = e.hpValid ? (e.hp > 0) : true;
        bool posEvent = (jump > E15_SPAWN_JUMP) || nearSpawn || sigChanged;
        if (hpOk && posEvent) {
            trk_note_transition(t, e, E15_ST_RESPAWNING);
        }
        break;
    }
    case E15_ST_RESPAWNING:
        t->respFrames++;
        if (t->respFrames >= 2) {
            trk_note_transition(t, e, E15_ST_ALIVE);
        }
        break;
    default:
        t->state = E15_ST_ALIVE;
        break;
    }
    (void)crust;
    t->hasLastP = true;
    memcpy(t->lastP, e.p, sizeof(t->lastP));
    t->lastWorldH = t->lastWorldH;
}

/* ---------------- global/base world-height medians ---------------- */
static float g_globH[64];
static int g_globHN = 0;
static int g_globHPos = 0;

static void glob_h_add(float h)
{
    if (!(h > 0.f) || !isfinite(h)) return;
    /* clamp to plausible player extents: garbage mesh points must not pollute
       the height median (a polluted median made every box 400 units = 4 m) */
    if (h < 80.f) h = 80.f;
    if (h > 300.f) h = 300.f;
    g_globH[g_globHPos & 63] = h;
    g_globHPos++;
    if (g_globHN < 64) g_globHN++;
}

static float glob_h_median(void)
{
    if (g_globHN <= 0) return 0.f;
    float tmp[64];
    int n = g_globHN > 64 ? 64 : g_globHN;
    for (int i = 0; i < n; i++) tmp[i] = g_globH[i];
    sortf(tmp, n);
    if (n & 1) return tmp[n / 2];
    return (tmp[n / 2 - 1] + tmp[n / 2]) * 0.5f;
}

static float expected_world_h(uint32_t model)
{
    float gm = glob_h_median();
    float bm = base_expected(model, gm);
    float h = (bm > 0.f && isfinite(bm)) ? bm : gm;
    if (!(h > 0.f) || !isfinite(h)) h = cfg.boxH;
    /* plausible player height window (0.8 m .. 3.0 m) */
    if (h < 80.f) h = 80.f;
    if (h > 300.f) h = 300.f;
    return h;
}

/* ---------------- silhouette measure ---------------- */
struct E15Measure {
    bool ok;
    float rect[4];
    int cand;
    int rej;
    int rejIdx[5];
    int boneRej[5];
    int boneRejN;
    int path;
    float worldH;
    float aspect;
    float screenH;
    float minY;
    float maxY;
    float anchor[3];
};

static void measure_entity(E15EntRec& e, E15Trk* t, const float m[16],
                           float vx, float vy, float vw, float vh,
                           float expectedH, E15Measure* out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->path = E15_PATH_UNKNOWN;
    if (!t) t = trk_find(e.ptr, true);
    int cap = 48;
    if (t && t->lastH > 0.f) {
        if (t->lastH < 40.f) cap = 48;
        else if (t->lastH < 90.f) cap = 24;
        else if (t->lastH < 160.f) cap = 12;
        else cap = 12;
    }
    cap = (int)((float)cap * g_adaptMult);
    if (cap < 6) cap = 6;
    if (cap > 48) cap = 48;
    g_lodProbeCap = cap;

    E15Pts* pts = &g_ptsBuf;
    memset(pts, 0, sizeof(*pts));
    double s0 = e15_now_us();

    /* entity origin in wp order (x, z_horiz, y_up) */
    const float ox = e.p[0];
    const float oy = e.p[2];   /* z_horiz */
    const float oz = e.p[1];   /* y_up */

    E15VertCache* vc = vert_cache_find(e.model);
    int nv = 0;
    if (vc && vc->valid) {
        /* translate cached local vertices, uniform re-sample to current cap */
        int lim = cap;
        if (lim > vc->n) lim = vc->n;
        if (lim > 4) {
            int step = vc->n / lim;
            if (step < 1) step = 1;
            int n = 0;
            for (int idx = 0; idx < vc->n && n < lim; idx += step) {
                pts->wp[n][0] = vc->local[idx][0] + ox;
                pts->wp[n][1] = vc->local[idx][1] + oy;
                pts->wp[n][2] = vc->local[idx][2] + oz;
                n++;
            }
            pts->n = n;
            nv = n;
            out->path = E15_PATH_VERTEX;
        }
    }
    if (nv < 4) {
        nv = collect_silhouette_vertex(e, pts);
        if (nv >= 4) {
            out->path = E15_PATH_VERTEX;
            if (vc && pts->n > 0) {
                int lim = pts->n;
                if (lim > E15_PROBE_MAX) lim = E15_PROBE_MAX;
                for (int i = 0; i < lim; i++) {
                    vc->local[i][0] = pts->wp[i][0] - ox;
                    vc->local[i][1] = pts->wp[i][1] - oy;
                    vc->local[i][2] = pts->wp[i][2] - oz;
                }
                vc->n = lim;
                vc->valid = (lim >= 4);
            }
        } else {
            int nb = collect_silhouette_bone(e, pts);
            if (nb >= 4) out->path = E15_PATH_BONE;
            else out->path = E15_PATH_FAIL;
        }
    }
    g_pt_sample_us += e15_now_us() - s0;

    /* Fallback: engine AABB (vec_for_min/max) when mesh vertex/bone collection
       yields nothing. Reuses the same projection + MAD rect path below. */
    if (pts->n < 4 && (g_vec_for_min || g_vec_for_max)) {
        float mn[3] = { 0, 0, 0 }, mx[3] = { 0, 0, 0 };
        bool mnOk = safe_vec_for_min(mn, (void*)(uintptr_t)e.ptr);
        bool mxOk = safe_vec_for_max(mx, (void*)(uintptr_t)e.ptr);
        if (mnOk && mxOk && mx[0] >= mn[0] && mx[1] >= mn[1] && mx[2] >= mn[2]) {
            pts->n = 0;
            for (int c = 0; c < 8; c++) {
                float x = (c & 1) ? mx[0] : mn[0];
                float yu = (c & 2) ? mx[1] : mn[1];
                float z = (c & 4) ? mx[2] : mn[2];
                pts_add(pts, x, z, yu);   /* -> wp (X, Z, Y_up) */
            }
            out->path = E15_PATH_VERTEX;
            /* rate-limited diagnostic: is the engine AABB sane? */
            {
                static ULONGLONG lastAD = 0;
                ULONGLONG nowAD = GetTickCount64();
                if (!lastAD || nowAD - lastAD >= 3000) {
                    lastAD = nowAD;
                    e15_log("[E15][AABB] mn=(%.0f,%.0f,%.0f) mx=(%.0f,%.0f,%.0f) dy=%.0f dz=%.0f model=%s",
                            mn[0], mn[1], mn[2], mx[0], mx[1], mx[2],
                            mx[1] - mn[1], mx[2] - mn[2],
                            e.nameOk ? e.name : "?");
                }
            }
        }
    }

    /* S4a fix (position+height box, G2 config): when all mesh-based extents
       fail, build the box from entity world position + configured height
       (cfg.boxH seed; learned height overrides once available) and width ratio
       (cfg.boxRatio). The 8 world corners go through the same projection + MAD
       path, so this is a real projected box, not a screen-space guess.
       Vertical anchoring follows g_anchorMode (calibrated from the local
       player): feet -> box grows upward from pos, center -> pos +- H/2,
       head -> box hangs downward from pos. */
    if (pts->n < 4) {
        float H = expectedH;
        if (!(H > 0.f) || !isfinite(H)) H = cfg.boxH;
        if (!(H > 0.f) || !isfinite(H)) H = 210.f;
        if (H < 100.f) H = 100.f;
        if (H > 300.f) H = 300.f;
        float W = H * cfg.boxRatio;
        if (!(W > 0.f) || !isfinite(W)) W = H * 0.42f;
        float px = e.p[0], pz = e.p[2];
        float y0 = e.p[1];
        if (g_anchorMode == 1) y0 = e.p[1] - H * 0.5f;
        else if (g_anchorMode == 2) y0 = e.p[1] - H;
        pts->n = 0;
        for (int c = 0; c < 8; c++) {
            float x = px + ((c & 1) ? W * 0.5f : -W * 0.5f);
            float y = y0 + ((c & 2) ? H : 0.f);
            float z = pz + ((c & 4) ? W * 0.5f : -W * 0.5f);
            pts_add(pts, x, y, z);   /* -> wp internal (X, Y_up, Z) */
        }
        out->path = E15_PATH_VERTEX;
    }

    out->cand = pts->n;
    if (pts->n < 4) return;

    float eh = expectedH;
    if (!(eh > 0.f) || !isfinite(eh)) eh = 0.f;
    pts_radius_filter(pts, eh, e);
    if (pts->n < 4) {
        out->rej = pts->rejN;
        for (int i = 0; i < pts->rejN && i < 5; i++) out->rejIdx[i] = pts->rejIdx[i];
        return;
    }
    float lo = 0.f, hi = 0.f;
    float anchor[3] = { 0, 0, 0 };
    pts_world_bounds(pts, &lo, &hi, anchor);
    out->worldH = hi - lo;
    out->minY = lo;
    out->maxY = hi;
    memcpy(out->anchor, anchor, sizeof(anchor));

    int proj = 0;
    int rej = pts->rejN;
    double p0 = e15_now_us();
    for (int i = 0; i < pts->n; i++) {
        float sx = 0.f, sy = 0.f;
        if (!project_manual(m, pts->wp[i], vx, vy, vw, vh, &sx, &sy)) {
            if (rej < 5) out->rejIdx[rej] = i;
            rej++;
            continue;
        }
        if (proj != i) memcpy(pts->wp[proj], pts->wp[i], sizeof(pts->wp[i]));
        pts->sx[proj] = sx;
        pts->sy[proj] = sy;
        proj++;
    }
    g_pt_project_us += e15_now_us() - p0;
    out->rej = rej;
    out->boneRejN = pts->boneRejN;
    for (int i = 0; i < pts->boneRejN && i < 5; i++) out->boneRej[i] = pts->boneRej[i];
    pts->n = proj;
    if (proj < 4) return;
    if (!robust_rect_mad(pts, out->rect)) return;
    float w = out->rect[2] - out->rect[0];
    float h = out->rect[3] - out->rect[1];
    if (!(w > 0.f) || !(h > 0.f) || !isfinite(w) || !isfinite(h)) return;
    out->screenH = h;
    out->aspect = w / (h > 1e-4f ? h : 1e-4f);
    out->ok = true;
}

/* ---------------- visibility (c_trace, SEH) ---------------- */
static bool trace_open_esp(uint32_t entPtr, const float fromEsp[3], const float toEsp[3])
{
    if (!g_c_trace || g_seh_off[SEH_CTRACE]) return false;
    float fromE[3] = { fromEsp[0], fromEsp[2], fromEsp[1] };
    float toE[3] = { toEsp[0], toEsp[2], toEsp[1] };
    float dx = toEsp[0] - fromEsp[0];
    float dy = toEsp[1] - fromEsp[1];
    float dz = toEsp[2] - fromEsp[2];
    float len = sqrtf(dx * dx + dy * dy + dz * dz);
    if (!isfinite(len) || len < 1.f) return false;
    const float stop = 0.90f;
    float endE[3] = { fromEsp[0] + dx * stop, fromEsp[2] + dz * stop, fromEsp[1] + dy * stop };
    (void)toE;
    float r = 0.f;
    if (!safe_ctrace(fromE, endE, 0.f, &r)) return false;
    if (r <= 0.f) return true;
    uint32_t hit = g_base ? lread32_silent(g_base + E15_HITENT_RVA) : 0;
    if (hit && hit == entPtr) return true;
    return (r >= len * stop * 0.995f);
}

static int entity_visibility(const E15EntRec& e, const E15Measure* ms,
                             const float camEsp[3], float fallbackH)
{
    if (!g_camOk) return 2;
    if (!g_c_trace || g_seh_off[SEH_CTRACE]) return 2;
    float yTop = e.p[1];
    float yBot = e.p[1];
    if (ms && ms->ok && isfinite(ms->maxY) && isfinite(ms->minY) &&
        ms->maxY > ms->minY + 1.f) {
        yTop = ms->maxY;
        yBot = ms->minY;
    } else if (fallbackH > 1.f && isfinite(fallbackH)) {
        /* bottom of the body relative to the anchored position */
        if (g_anchorMode == 0) yBot = e.p[1];               /* pos = feet */
        else if (g_anchorMode == 1) yBot = e.p[1] - fallbackH * 0.5f;
        else yBot = e.p[1] - fallbackH;                     /* pos = head */
    } else {
        return 2;
    }
    float p[3][3] = {
        { e.p[0], yBot + (yTop - yBot) * 0.55f, e.p[2] },
        { e.p[0], yTop, e.p[2] },
        { e.p[0], yBot, e.p[2] }
    };
    int openN = 0;
    for (int k = 0; k < 3; k++) {
        if (trace_open_esp(e.ptr, camEsp, p[k])) openN++;
    }
    return (openN >= 2) ? 1 : 2; /* 1 visible, 2 through wall */
}

/* ---------------- colors / drawing ---------------- */
static ImU32 col_rgb_u32(const float rgb[3], int alpha)
{
    int r = (int)e15_clampf(rgb ? rgb[0] * 255.f : 255.f, 0.f, 255.f);
    int g = (int)e15_clampf(rgb ? rgb[1] * 255.f : 255.f, 0.f, 255.f);
    int b = (int)e15_clampf(rgb ? rgb[2] * 255.f : 255.f, 0.f, 255.f);
    if (alpha < 0) alpha = 0;
    if (alpha > 255) alpha = 255;
    return IM_COL32(r, g, b, alpha);
}

static int g_e15_gateSkip = 0;

static ImU32 wall_color_u32(int alpha)
{
    unsigned long v = 0xFF00FFul;
    if (cfg.wallColorA[0]) {
        char* end = NULL;
        unsigned long p = strtoul(cfg.wallColorA, &end, 16);
        if (end != cfg.wallColorA) v = p;
    }
    /* BGR hex: low byte R, middle G, high B */
    int r = (int)(v & 0xFFu);
    int g = (int)((v >> 8) & 0xFFu);
    int b = (int)((v >> 16) & 0xFFu);
    if (alpha < 0) alpha = 0;
    if (alpha > 255) alpha = 255;
    return IM_COL32(r, g, b, alpha);
}

static void draw_corner_box(ImDrawList* dl, float l, float t, float r, float b,
                            int th, ImU32 col, bool fill, ImU32 fillCol)
{
    if (!dl) return;
    float w = r - l, h = b - t;
    if (!(w > 0.f) || !(h > 0.f)) return;
    if (fill) dl->AddRectFilled(ImVec2(l, t), ImVec2(r, b), fillCol);
    float cl = (w < h ? w : h) * 0.28f;
    if (cl < 3.f) cl = 3.f;
    if (cl > w * 0.5f) cl = w * 0.5f;
    if (cl > h * 0.5f) cl = h * 0.5f;
    if (th < 1) th = 1;
    if (th > 2) th = 2;
    int a = (int)((col >> 24) & 0xFFu);
    ImU32 dark = IM_COL32(0, 0, 0, a);
    const float dth = (float)th + 2.f;
    /* dark outline then 1-2px color line: corners only (corner style) */
    float pts[8][4] = {
        { l, t, l + cl, t }, { l, t, l, t + cl },
        { r, t, r - cl, t }, { r, t, r, t + cl },
        { l, b, l + cl, b }, { l, b, l, b - cl },
        { r, b, r - cl, b }, { r, b, r, b - cl }
    };
    for (int i = 0; i < 8; i++) {
        dl->AddLine(ImVec2(pts[i][0], pts[i][1]), ImVec2(pts[i][2], pts[i][3]),
                    dark, dth);
    }
    for (int i = 0; i < 8; i++) {
        dl->AddLine(ImVec2(pts[i][0], pts[i][1]), ImVec2(pts[i][2], pts[i][3]),
                    col, (float)th);
    }
}

static void e15_draw_text(ImDrawList* dl, ImFont* font, float fsz,
                          ImVec2 pos, ImU32 col, const char* s)
{
    if (!dl || !s || !*s) return;
    if (cfg.textShadow) {
        int a = (int)((col >> 24) & 0xFFu);
        ImU32 sh = IM_COL32(0, 0, 0, (a * 3) / 4);
        if (font) dl->AddText(font, fsz, ImVec2(pos.x + 1.f, pos.y + 1.f), sh, s);
        else dl->AddText(ImVec2(pos.x + 1.f, pos.y + 1.f), sh, s);
        g_e15_stat_shadow++;
    }
    if (font) dl->AddText(font, fsz, pos, col, s);
    else dl->AddText(pos, col, s);
}

static float e15_text_w(ImFont* font, float fsz, const char* s)
{
    if (!s) return 0.f;
    if (font) {
        ImVec2 sz = font->CalcTextSizeA(fsz, FLT_MAX, 0.f, s);
        if (isfinite(sz.x)) return sz.x;
    }
    return (float)strlen(s) * fsz * 0.55f;
}

static void log_entity_debug(const E15EntRec& e, const E15Trk* t,
                             const E15Measure* ms, int gateMask, int forced,
                             float baseH)
{
    if (!t) return;
    ULONGLONG now = GetTickCount64();
    E15Trk* mt = (E15Trk*)t;
    if (!cfg.espDebug) {
        /* always log gate/latch changes once, even without debug overlay */
        if (gateMask == mt->lastLoggedGate) return;
        if (gateMask == 0 && mt->lastDbgLog != 0) return;
        if (gateMask == 0 && mt->lastDbgLog == 0) return;
    } else {
        if (t->lastDbgLog && now - t->lastDbgLog < 1000) return;
    }
    if (mt->lastDbgLog) mt->dbgLogged = true;
    mt->lastDbgLog = now;
    mt->lastLoggedGate = gateMask;
    char rej[80];
    rej[0] = 0;
    if (ms) {
        for (int i = 0; i < 5 && i < ms->rej; i++) {
            char one[16];
            snprintf(one, sizeof(one), "%s%d", i ? "," : "", ms->rejIdx[i]);
            size_t l = strlen(rej);
            if (l + strlen(one) + 1 < sizeof(rej)) strcat(rej, one);
        }
    }
    char bones[96];
    bones[0] = 0;
    if (ms) {
        for (int i = 0; i < 5 && i < ms->boneRejN; i++) {
            char one[20];
            int v = ms->boneRej[i];
            snprintf(one, sizeof(one), "%s%d:r%d", i ? "," : "", v & 0xFFF, (v >> 12) & 0xF);
            size_t l = strlen(bones);
            if (l + strlen(one) + 1 < sizeof(bones)) strcat(bones, one);
        }
    }
    e15_log("[E15][DBG] ptr=0x%08X model=%s cand=%d rej=%d rej5=%s bones=%s path=%d "
            "aspect=%.2f h=%.1f base=%.1f gate=%d forced=%d latch=%d "
            "S1=%d S2=%d S3=%d S4=%d seh=%ld",
            (unsigned)e.ptr, e.nameOk ? e.name : "?",
            ms ? ms->cand : 0, ms ? ms->rej : 0, rej, bones,
            ms ? ms->path : 0, ms ? ms->aspect : 0.f,
            ms ? ms->screenH : 0.f, baseH, gateMask, forced,
            t->state, t->lastS1 ? 1 : 0, t->lastS2 ? 1 : 0,
            t->lastS3 ? 1 : 0, t->lastS4 ? 1 : 0, (long)g_seh_total);
}

static void draw_entity(ImDrawList* dl, const E15EntRec& e, E15Trk* t,
                        const E15Measure* ms, float l, float t0, float r, float b,
                        float vx, float vy, float vw, float vh,
                        const float colorRgb[3], bool through, int alphaMul,
                        float baseH)
{
    if (!dl || !t) return;
    /* bbox katmani (esp_box.cpp) aktifken kutu oradan gelir; bu entity
       icin bbox kutusu yoksa (latch/filtre) yazi da cizilmez, ayni
       karede kaybolur. Varsa yazilar bbox kutusuna demirlenir. */
    if (esp_box_active()) {
        float er[4];
        if (!esp_box_rect((uintptr_t)e.ptr, er)) return;
        l = er[0]; t0 = er[1]; r = er[2]; b = er[3];
    }
    double d0 = e15_now_us();
    float pad = ((r - l) < (b - t0) ? (r - l) : (b - t0)) * 0.015f;
    l -= pad; t0 -= pad; r += pad; b += pad;
    /* edge clamp */
    if (l < vx) l = vx;
    if (r > vx + vw) r = vx + vw;
    if (t0 < vy) t0 = vy;
    if (b > vy + vh) b = vy + vh;
    float h = b - t0;
    if (h < 6.f) { g_e15_gateSkip++; return; }
    if (r - l < 1.f) return;

    int alpha = (alphaMul * 255) / 255;
    if (alpha < 0) alpha = 0;
    if (alpha > 255) alpha = 255;
    ImU32 col = col_rgb_u32(colorRgb, alpha);
    int th = (int)(cfg.thick + 0.5f);
    if (th < 1) th = 1;
    if (th > 2) th = 2;
    g_e15_stat_thick = (float)th;

    if (cfg.box && !esp_box_active()) {
        ImU32 fillCol = col_rgb_u32(colorRgb, (22 * alpha) / 255);
        draw_corner_box(dl, l, t0, r, b, th, col, cfg.fill, fillCol);
        g_e15_stat_box++;
        if (cfg.fill) g_e15_stat_fill++;
    }

    ImFont* font = ui::f14 ? ui::f14 : ImGui::GetFont();
    float baseFs = ImGui::GetFontSize();
    if (!(baseFs > 1.f) || !isfinite(baseFs)) baseFs = 14.f;
    float fsz = baseFs * e15_clampf(cfg.fontScale, 60.f, 200.f) / 100.f;
    if (fsz < 8.f) fsz = 8.f;
    if (fsz > 48.f) fsz = 48.f;
    g_e15_stat_font = fsz;

    /* hp bar / name only when closer than info range */
    const bool nearInfo = (!e.hasDist || e.dist <= E15_NEAR_INFO_UNITS);

    /* name + distance 4px above top edge */
    if (nearInfo && cfg.nm) {
        char nm[96];
        const char* src = e.nameOk ? e.name : "?";
        if (cfg.dist && e.hasDist) {
            snprintf(nm, sizeof(nm), "%s %.0fm", src, e.dist / E15_UNITS_PER_M);
            g_e15_stat_dist++;
        } else {
            snprintf(nm, sizeof(nm), "%s", src);
        }
        float tw = e15_text_w(font, fsz, nm);
        if (tw > g_e15_stat_namew) g_e15_stat_namew = tw;
        float ty = t0 - 4.f - fsz;
        if (ty < vy) ty = t0 + 2.f;
        e15_draw_text(dl, font, fsz, ImVec2(l, ty), col, nm);
        g_e15_stat_name++;
    } else if (nearInfo && cfg.dist && e.hasDist) {
        char db[32];
        snprintf(db, sizeof(db), "%.0fm", e.dist / E15_UNITS_PER_M);
        float ty = t0 - 4.f - fsz;
        if (ty < vy) ty = t0 + 2.f;
        e15_draw_text(dl, font, fsz, ImVec2(l, ty), col, db);
        g_e15_stat_dist++;
    }

    /* hp bar outside left of box */
    if (nearInfo && cfg.hpBar && e.hpValid) {
        float ratio = (float)e.hp / 100.f;
        ratio = e15_clampf(ratio, 0.f, 1.f);
        float bw = 3.f;
        float bx = l - 3.f - bw;
        if (bx < vx) bx = vx;
        ImU32 bg = col_rgb_u32(colorRgb, (96 * alpha) / 255);
        ImU32 fg = col_rgb_u32(colorRgb, alpha);
        dl->AddRectFilled(ImVec2(bx, t0), ImVec2(bx + bw, b), bg);
        float fh = (b - t0) * ratio;
        if (fh > 0.5f)
            dl->AddRectFilled(ImVec2(bx, b - fh), ImVec2(bx + bw, b), fg);
        g_e15_stat_hp++;
        g_e15_stat_hp_valid++;
    }

    if (cfg.espDebug) {
        char db[128];
        snprintf(db, sizeof(db), "n%d r%d a%.2f b%.0f%s",
                 ms ? ms->cand : 0, ms ? ms->rej : 0,
                 ms ? ms->aspect : 0.f, baseH,
                 (t->forced ? " F" : ""));
        e15_draw_text(dl, font, fsz * 0.85f, ImVec2(r + 3.f, t0), col, db);
    }
    if (cfg.teamDebug) {
        char tb[32];
        snprintf(tb, sizeof(tb), "T=%d", e.kind);
        e15_draw_text(dl, font, fsz * 0.85f, ImVec2(r + 3.f, t0 + fsz + 2.f), col, tb);
    }
    (void)through;
    g_pt_draw_us += e15_now_us() - d0;
}

/* ---------------- per-entity pipeline ---------------- */
static void process_entity(E15EntRec& e, const float m[16],
                           float vx, float vy, float vw, float vh,
                           ImDrawList* dl, bool allowDraw)
{
    E15Trk* t = trk_find(e.ptr, true);
    if (!t) return;
    t->lastFrame = g_frameNo;
    t->lastSeen = g_nowMs;
    if (e.model) t->model = e.model;

    /* skip drawing for non-player models, but keep tracker state */
    if (!e.isPlayer || e.self) {
        /* anchor calibration BEFORE the self-skip: local player's camera
           height above its own position identifies feet/center/head */
        if (e.self && e.posOk && g_camOk && e.nameOk &&
            (strncmp(e.name, "CHAR_", 5) == 0 || strncmp(e.name, "FPS_", 4) == 0)) {
            float d = g_camEsp[1] - e.p[1];
            if (isfinite(d) && d >= 0.f && d <= 300.f) {
                if (d > g_anchorMax) {
                    g_anchorMax = d;
                    int mode = (d >= 120.f) ? 0 : (d >= 40.f) ? 1 : 2;
                    if (mode != g_anchorMode) {
                        g_anchorMode = mode;
                        e15_log("[E15][ANCH] mod=%d (goz=%.0f birim) -> pos %s",
                                mode, d, mode == 0 ? "AYAK" : mode == 1 ? "MERKEZ" : "BAS");
                    }
                }
                ULONGLONG nowA = GetTickCount64();
                if (nowA - g_anchorLogT >= 3000) {
                    g_anchorLogT = nowA;
                    e15_log("[E15][ANCH] goz-yuksekligi=%.0f mod=%d max=%.0f",
                            d, g_anchorMode, g_anchorMax);
                }
            }
        }
        t->vis = 2;
        return;
    }

    /* D2.4: beyond 160 m vanish entirely (no measure, no draw); tracker state
       is still advanced by trk_update_state in the frame loop. */
    if (e.hasDist && e.dist > E15_FAR_CULL_UNITS) {
        t->vis = 2;
        return;
    }

    float baseH = expected_world_h(e.model);
    if (g_phase < 4) {
        /* phase 3 legacy A/B gate: simple projected marker only */
        if (allowDraw && t->state != E15_ST_DEAD &&
            !(cfg.teamMode == 1 && g_teamResolved && e.kind == 2) &&
            !(cfg.teamMode == 2 && g_teamResolved && e.kind != 2)) {
            float sx = 0.f, sy = 0.f;
            if (!project_manual(m, e.p, vx, vy, vw, vh, &sx, &sy)) return;
            if (sx < vx || sx > vx + vw || sy < vy || sy > vy + vh) return;
            ImDrawList* dl = ImGui::GetForegroundDrawList();
            float cr[3];
            if (!g_teamResolved || e.kind == 0) {
                cr[0] = cfg.colUnkC[0]; cr[1] = cfg.colUnkC[1]; cr[2] = cfg.colUnkC[2];
            } else if (e.kind == 2) {
                cr[0] = cfg.colTeamC[0]; cr[1] = cfg.colTeamC[1]; cr[2] = cfg.colTeamC[2];
            } else {
                cr[0] = cfg.colEnemy[0]; cr[1] = cfg.colEnemy[1]; cr[2] = cfg.colEnemy[2];
            }
            if (dl) {
                dl->AddRectFilled(ImVec2(sx - 3.f, sy - 3.f),
                                  ImVec2(sx + 3.f, sy + 3.f),
                                  col_rgb_u32(cr, 255));
                g_e15_drawn++;
                g_e15_stat_proj++;
                g_e15_stat_dot++;
            }
        }
        return;
    }
    E15Measure ms;
    bool measured = false;
    if (g_phase >= 4) {
        measure_entity(e, t, m, vx, vy, vw, vh, baseH, &ms);
        measured = ms.ok;
        if (ms.ok) {
            g_e15_stat_proj++;
            trk_push_height(t, ms.screenH);
            t->lastWorldH = ms.worldH;
            /* compare vec_to_screen 3 points once per second */
            if (!g_lastV2sCheck || g_nowMs - g_lastV2sCheck >= 1000) {
                g_lastV2sCheck = g_nowMs;
                float pts3[3][3] = {
                    { e.p[0], ms.maxY, e.p[2] },
                    { e.p[0], (ms.minY + ms.maxY) * 0.5f, e.p[2] },
                    { e.p[0], ms.minY, e.p[2] }
                };
                compare_vec_to_screen(m, pts3, vx, vy, vw, vh);
            }
        }
    }

    /* visibility: c_trace only needed for wall hide (0) / distinct color (1)
       or aim visibility. Default wall=2 (opaque) skips the 3 c_trace/frame. */
    if (cfg.wall < 2 || cfg.aimVis || cfg.aim)
        t->vis = entity_visibility(e, measured ? &ms : NULL, g_camEsp, t->lastWorldH);
    else
        t->vis = 2;

    /* S4a fix: box must disappear the moment the player dies -> DYING is
       already hidden (no 150 ms fade). */
    bool deadState = (t->state == E15_ST_DEAD || t->state == E15_ST_DYING);
    bool drawThis = allowDraw && !deadState && g_phase >= 4;
    /* teamMode 1 = sadece dusman (notr/unk gorunur, kendi takim gizli);
       teamMode 2 = sadece kendi takim (dusman + notr gizli) */
    if (cfg.teamMode == 1 && g_teamResolved && e.kind == 2) drawThis = false;
    if (cfg.teamMode == 2 && g_teamResolved && e.kind != 2) drawThis = false;
    if (cfg.wall == 0 && t->vis == 2) drawThis = false;
    if (cfg.whMode == 2) drawThis = false;
    /* kutu acma anahtari artik yalniz kutuyu etkiler; isim/mesafe ayri
       (adam cizilmiyorsa yazi da cizilmez - draw_entity bbox rect ister) */
    if (!g_teamResolved) { /* filter off, all gray */ }

    int gateMask = 0;
    bool accepted = false;
    float newRect[4] = { 0, 0, 0, 0 };
    bool haveNewRect = false;
    bool forcedNow = false;
    bool useLast = false;

    if (g_phase >= 4) {
        if (measured) {
            float w = ms.rect[2] - ms.rect[0];
            float h = ms.rect[3] - ms.rect[1];
            if (g_phase >= 5) {
                if (ms.aspect > 2.2f) gateMask |= 1;                 /* a */
                if (baseH > 0.f && (ms.worldH > baseH * 1.25f ||
                                    ms.worldH < baseH * 0.55f)) gateMask |= 2; /* b */
                if (w > h * 1.6f) gateMask |= 4;                     /* c */
                if (t->hasRect && t->lastH > 1.f) {
                    float d = fabsf(h - t->lastH) / t->lastH;
                    if (d > 0.60f) gateMask |= 8;                    /* d */
                }
                if (h < 6.f) gateMask |= 16;                         /* e */
            }
            t->lastGateMask = gateMask;
            if (gateMask) {
                t->rejectStreak++;
                if (t->rejectStreak >= 3) {
                    forcedNow = true;
                    t->forced = 1;
                    t->rejectStreak = 0;
                    memcpy(newRect, ms.rect, sizeof(newRect));
                    haveNewRect = true;
                    e15_log("[E15][GATE] forced accept ptr=0x%08X model=%s gate=0x%X h=%.1f base=%.1f",
                            (unsigned)e.ptr, e.nameOk ? e.name : "?", gateMask, h, baseH);
                } else {
                    t->missFrames++;
                }
                gateMask |= 0x100;
            } else {
                t->rejectStreak = 0;
                memcpy(newRect, ms.rect, sizeof(newRect));
                haveNewRect = true;
                accepted = true;
            }
        } else {
            t->missFrames++;
            t->lastGateMask = -1;
        }

        /* base update from healthy near rects */
        if (accepted && measured && e.hasDist &&
            e.dist < E15_NEAR_MODEL_M * E15_UNITS_PER_M &&
            ms.worldH > 0.f && isfinite(ms.worldH)) {
            E15BaseEnt* b = base_find(e.model, true);
            if (b) base_add(b, ms.worldH);
            glob_h_add(ms.worldH);
        }

        if (haveNewRect) {
            t->missFrames = 0;
            /* LOD bucket 2-frame average on bucket change */
            int bucket = (newRect[3] - newRect[1] < 40.f) ? 0 :
                         ((newRect[3] - newRect[1] < 90.f) ? 1 :
                          ((newRect[3] - newRect[1] < 160.f) ? 2 : 3));
            if (t->hasRect) {
                if (bucket != t->lodBucket) {
                    for (int i = 0; i < 4; i++)
                        newRect[i] = (newRect[i] + t->lastGood[i]) * 0.5f;
                    t->lodBucket = bucket;
                    t->lodAvgFrames = 1;
                } else if (t->lodAvgFrames > 0) {
                    for (int i = 0; i < 4; i++)
                        newRect[i] = (newRect[i] + t->lastGood[i]) * 0.5f;
                    t->lodAvgFrames--;
                }
            } else {
                t->lodBucket = bucket;
            }
            memcpy(t->lastGood, newRect, sizeof(newRect));
            t->hasRect = true;
            /* smoothing 0.35, snap > 40 px */
            if (!t->hasSmooth) {
                memcpy(t->smooth, newRect, sizeof(newRect));
                t->hasSmooth = true;
            } else {
                float maxd = 0.f;
                for (int i = 0; i < 4; i++) {
                    float d = fabsf(newRect[i] - t->smooth[i]);
                    if (d > maxd) maxd = d;
                }
                if (maxd > 40.f) {
                    memcpy(t->smooth, newRect, sizeof(newRect));
                } else {
                    for (int i = 0; i < 4; i++)
                        t->smooth[i] = t->smooth[i] * 0.65f + newRect[i] * 0.35f;
                }
            }
        } else if (t->hasRect && t->missFrames <= 3) {
            useLast = true; /* last good max 3 frames */
        }

        log_entity_debug(e, t, measured ? &ms : NULL, gateMask,
                         (forcedNow || t->forced) ? 1 : 0, baseH);

        if (drawThis && (haveNewRect || useLast) && t->hasSmooth) {
            float l = t->smooth[0], t0 = t->smooth[1];
            float r = t->smooth[2], b = t->smooth[3];
            float colorRgb[3];
            bool through = (t->vis == 2);
            int alphaMul = 255;
            if (through && cfg.wall == 1) {
                ImU32 wc = wall_color_u32(255);
                colorRgb[0] = (float)(wc & 0xFFu) / 255.f;
                colorRgb[1] = (float)((wc >> 8) & 0xFFu) / 255.f;
                colorRgb[2] = (float)((wc >> 16) & 0xFFu) / 255.f;
            } else if (!g_teamResolved || t->state == E15_ST_RESPAWNING || e.kind == 0) {
                colorRgb[0] = cfg.colUnkC[0];
                colorRgb[1] = cfg.colUnkC[1];
                colorRgb[2] = cfg.colUnkC[2];
            } else if (e.kind == 2) {
                colorRgb[0] = cfg.colTeamC[0];
                colorRgb[1] = cfg.colTeamC[1];
                colorRgb[2] = cfg.colTeamC[2];
            } else {
                colorRgb[0] = cfg.colEnemy[0];
                colorRgb[1] = cfg.colEnemy[1];
                colorRgb[2] = cfg.colEnemy[2];
            }
            if (through) g_e15_stat_behind++;
            if (t->state == E15_ST_RESPAWNING) g_e15_stat_noviz++;
            if (e.kind == 1) g_e15_stat_enemy++;
            else if (e.kind == 2) g_e15_stat_team++;
            else g_e15_stat_unk++;
            if (g_e15_drawn < E15_MAX_DRAW) {
                draw_entity(dl, e, t, measured ? &ms : NULL,
                            l, t0, r, b, vx, vy, vw, vh,
                            colorRgb, through, alphaMul, baseH);
                t->everDrawn = true;
                g_e15_drawn++;
                /* S4a kutu boyu: bbox katmani aktifse onun kutusu olcer */
                float bh = b - t0;
                float er[4];
                if (esp_box_active() && esp_box_rect((uintptr_t)e.ptr, er) &&
                    er[3] > er[1]) {
                    bh = er[3] - er[1];
                }
                if (bh > 0.f) g_selfBoxHSum += (double)bh;
            }
        }
    }
}

/* ============================================================
   FLAGS: proof (T1-T4 + scan), table, write/restore
   ============================================================ */
static CRITICAL_SECTION g_flagCs;
static INIT_ONCE g_flagOnce = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK flag_once_cb(PINIT_ONCE, PVOID, PVOID*)
{
    InitializeCriticalSection(&g_flagCs);
    return TRUE;
}
static void flag_lock_init(void)
{
    InitOnceExecuteOnce(&g_flagOnce, flag_once_cb, NULL, NULL);
}

struct E15FlagSlot {
    uint32_t ptr;
    bool used;
    bool bad;
    uint32_t stamp;
    uint32_t orig;
    uint32_t applied;
    bool haveOrig;
};
static E15FlagSlot g_flagSlots[32];
static uint32_t g_flagSlotStamp = 0;
static int g_flagSuspicious = 0;
static bool g_flagTableUsed = false;
static bool g_flagProven = false;
static bool g_proofFailed = false;
static bool g_flagStop = false;

static void flag_restore_table_locked(const char* why)
{
    bool any = false;
    for (int i = 0; i < 32; i++) {
        E15FlagSlot& s = g_flagSlots[i];
        if (!s.used || s.bad || !s.haveOrig) continue;
        if (s.applied == s.orig) { s.used = false; continue; }
        uintptr_t addr = (uintptr_t)s.ptr + (uintptr_t)g_off_flags;
        bool ok = write_u32(addr, s.orig);
        if (!ok) {
            e15_log("restore fail 0x%08X (retry)", (unsigned)s.ptr);
            ok = write_u32(addr, s.orig);
            if (!ok) e15_log("restore fail 0x%08X", (unsigned)s.ptr);
        }
        if (ok) { s.applied = s.orig; any = true; }
        s.used = false;
    }
    if (any && why) e15_log("[E15][FLAG] restore all (%s)", why);
    g_flagTableUsed = false;
}

/* oracle protocol for proof: code writes prompt, external visual checker
   writes 1/0 to reply. Fail-closed when no reply. */
static void proof_oracle_clear(void)
{
    DeleteFileA("C:\\zula\\proof_reply.txt");
}

static void proof_oracle_prompt(const char* stage, uint32_t ptr, uint32_t off,
                                uint32_t orig, uint32_t want)
{
    char b[192];
    int n = snprintf(b, sizeof(b),
                     "stage=%s ptr=0x%08X off=0x%X orig=0x%08X want=0x%08X\r\n",
                     stage ? stage : "?", (unsigned)ptr, (unsigned)off,
                     (unsigned)orig, (unsigned)want);
    if (n <= 0) return;
    HANDLE h = CreateFileA("C:\\zula\\proof_prompt.txt", GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    WriteFile(h, b, (DWORD)n, &wr, NULL);
    CloseHandle(h);
}

static int proof_oracle_read(void)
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

enum {
    PR_IDLE = 0, PR_T1, PR_T2_WRITE, PR_T2_WAIT, PR_T3_WAIT,
    PR_T4_WRITE, PR_T4_WAIT, PR_SCAN, PR_SCAN_WAIT, PR_DONE
};
static int g_prState = PR_IDLE;
static ULONGLONG g_prT = 0;
static uint32_t g_prCand[3];
static int g_prN = 0;
static int g_prIdx = 0;
static int g_prReads = 0;
static uint32_t g_prVal = 0;
static uint32_t g_prOrig = 0;
static uint32_t g_prOff = 0x34;
static int g_prT4Pass = 0;
static int g_prScanOff = 0;

static void proof_restore_cand(uint32_t ptr, uint32_t orig)
{
    if (!ptr) return;
    write_u32((uintptr_t)ptr + g_prOff, orig);
}

static void proof_fail(const char* why, uint32_t ptr, uint32_t orig)
{
    if (ptr) proof_restore_cand(ptr, orig);
    e15_log("[E15][PROOF] FAIL %s -> whMode yazim kapali", why ? why : "?");
    g_proofFailed = true;
    g_prState = PR_DONE;
    proof_oracle_clear();
}

static void proof_tick(void)
{
    if (!g_ver_ok || !cheat_ver_ok()) return;
    if (g_prState == PR_DONE || g_proofFailed || g_flagStop) return;
    if (g_prState == PR_IDLE) {
        g_prOff = g_off_flags ? g_off_flags : 0x34u;
        g_prN = 0;
        for (int i = 0; i < g_entN && g_prN < 3; i++) {
            E15EntRec& e = g_ent[i];
            if (e.self || !e.isPlayer || !e.model) continue;
            uint32_t v = 0;
            if (!lread32((uintptr_t)e.ptr + g_prOff, &v)) continue;
            if (v == 0u || v == 0xFFFFFFFFu) continue;
            bool dup = false;
            for (int k = 0; k < g_prN; k++) if (g_prCand[k] == e.ptr) dup = true;
            if (dup) continue;
            g_prCand[g_prN++] = e.ptr;
        }
        if (g_prN < 3) {
            static ULONGLONG s_prIdle = 0;
            ULONGLONG now = GetTickCount64();
            if (!s_prIdle || now - s_prIdle >= 5000) {
                s_prIdle = now;
                e15_log("[E15][PROOF] aday=%d < 3 -> bekleniyor", g_prN);
            }
            return;
        }
        g_prReads = 0;
        g_prState = PR_T1;
        e15_log("[E15][PROOF] start off=0x%X cand=0x%08X,0x%08X,0x%08X",
                g_prOff, g_prCand[0], g_prCand[1], g_prCand[2]);
        return;
    }
    if (g_prState == PR_T1) {
        uint32_t v = 0;
        if (!lread32((uintptr_t)g_prCand[0] + g_prOff, &v)) {
            proof_fail("T1 read fail", 0, 0);
            return;
        }
        if (g_prReads == 0) {
            g_prVal = v;
        } else if (v != g_prVal) {
            proof_fail("T1 unstable", 0, 0);
            return;
        }
        g_prReads++;
        if (g_prReads >= 5) {
            g_prOrig = g_prVal;
            g_prState = PR_T2_WRITE;
            e15_log("[E15][PROOF] T1 OK 5 reads stable orig=0x%08X", g_prOrig);
        }
        return;
    }
    if (g_prState == PR_T2_WRITE) {
        uint32_t want = g_prOrig | E15_FLAG_BIT;
        bool ok = write_u32((uintptr_t)g_prCand[0] + g_prOff, want);
        if (!ok) { proof_fail("T2 write fail", 0, 0); return; }
        proof_oracle_clear();
        proof_oracle_prompt("T2", g_prCand[0], g_prOff, g_prOrig, want);
        g_prT = GetTickCount64();
        g_prState = PR_T2_WAIT;
        return;
    }
    if (g_prState == PR_T2_WAIT) {
        ULONGLONG now = GetTickCount64();
        if (now - g_prT < 300) return;
        int rep = proof_oracle_read();
        if (rep == 1) {
            proof_restore_cand(g_prCand[0], g_prOrig);
            e15_log("[E15][PROOF] T2 OK behind-wall visible ptr=0x%08X", g_prCand[0]);
            proof_oracle_clear();
            proof_oracle_prompt("T3", g_prCand[0], g_prOff, g_prOrig, g_prOrig);
            g_prT = now;
            g_prState = PR_T3_WAIT;
        } else if (rep == 2 || now - g_prT >= 2500) {
            proof_restore_cand(g_prCand[0], g_prOrig);
            e15_log("[E15][PROOF] T2 FAIL -> scan 0x00..0x200 step 4");
            g_prScanOff = 0;
            g_prState = PR_SCAN;
        }
        return;
    }
    if (g_prState == PR_T3_WAIT) {
        ULONGLONG now = GetTickCount64();
        if (now - g_prT < 300) return;
        uint32_t cur = 0;
        bool rbOk = lread32((uintptr_t)g_prCand[0] + g_prOff, &cur) && cur == g_prOrig;
        int rep = proof_oracle_read();
        if (rbOk && rep == 1) {
            e15_log("[E15][PROOF] T3 OK restore orig model normal ptr=0x%08X", g_prCand[0]);
            g_prT4Pass = 0;
            g_prIdx = 0;
            g_prState = PR_T4_WRITE;
        } else if (rep == 2 || now - g_prT >= 2500) {
            proof_fail("T3 restore fail", 0, 0);
        }
        return;
    }
    if (g_prState == PR_T4_WRITE) {
        if (g_prIdx >= 3) {
            if (g_prT4Pass >= 3) {
                g_flagProven = true;
                g_prState = PR_DONE;
                e15_log("[E15][PROOF] T4 OK 3/3 bots -> flag writes enabled");
                proof_oracle_clear();
            } else {
                proof_fail("T4 < 3/3", 0, 0);
            }
            return;
        }
        uint32_t ptr = g_prCand[g_prIdx];
        uint32_t orig = 0;
        if (!lread32((uintptr_t)ptr + g_prOff, &orig) ||
            orig == 0u || orig == 0xFFFFFFFFu) {
            proof_fail("T4 orig invalid", 0, 0);
            return;
        }
        g_prOrig = orig;
        uint32_t want = orig | E15_FLAG_BIT;
        bool ok = write_u32((uintptr_t)ptr + g_prOff, want);
        if (!ok) { proof_fail("T4 write fail", 0, 0); return; }
        proof_oracle_clear();
        proof_oracle_prompt("T4", ptr, g_prOff, orig, want);
        g_prT = GetTickCount64();
        g_prState = PR_T4_WAIT;
        return;
    }
    if (g_prState == PR_T4_WAIT) {
        ULONGLONG now = GetTickCount64();
        if (now - g_prT < 300) return;
        int rep = proof_oracle_read();
        uint32_t ptr = g_prCand[g_prIdx];
        proof_restore_cand(ptr, g_prOrig);
        if (rep == 1) {
            uint32_t cur = 0;
            bool rb = lread32((uintptr_t)ptr + g_prOff, &cur) && cur == g_prOrig;
            if (rb) g_prT4Pass++;
            else { proof_fail("T4 restore fail", 0, 0); return; }
            g_prIdx++;
            g_prState = PR_T4_WRITE;
        } else if (rep == 2 || now - g_prT >= 2500) {
            proof_fail("T4 fail", 0, 0);
        }
        return;
    }
    if (g_prState == PR_SCAN) {
        if (g_prScanOff > 0x200) {
            proof_fail("scan 0x00..0x200 bulunamadi", 0, 0);
            return;
        }
        uint32_t ptr = g_prCand[0];
        uint32_t orig = 0;
        int off = g_prScanOff;
        if (!lread32((uintptr_t)ptr + (uintptr_t)off, &orig) ||
            orig == 0u || orig == 0xFFFFFFFFu) {
            g_prScanOff += 4;
            return;
        }
        g_prOrig = orig;
        uint32_t want = orig | E15_FLAG_BIT;
        if (!write_u32((uintptr_t)ptr + (uintptr_t)off, want)) {
            g_prScanOff += 4;
            return;
        }
        proof_oracle_clear();
        proof_oracle_prompt("SCAN", ptr, (uint32_t)off, orig, want);
        g_prT = GetTickCount64();
        g_prState = PR_SCAN_WAIT;
        return;
    }
    if (g_prState == PR_SCAN_WAIT) {
        ULONGLONG now = GetTickCount64();
        if (now - g_prT < 300) return;
        int rep = proof_oracle_read();
        uint32_t ptr = g_prCand[0];
        write_u32((uintptr_t)ptr + (uintptr_t)g_prScanOff, g_prOrig);
        if (rep == 1) {
            g_off_flags = (uint32_t)g_prScanOff;
            e15_log("[E15][PROOF] found by scan offset=0x%X", g_prScanOff);
            proof_oracle_clear();
            g_prT4Pass = 0;
            g_prIdx = 0;
            g_prOff = g_off_flags;
            g_prState = PR_T4_WRITE;
        } else {
            g_prScanOff += 4;
            g_prState = PR_SCAN;
        }
        return;
    }
}

static E15FlagSlot* flag_slot_find(uint32_t ptr, bool create)
{
    E15FlagSlot* freeS = NULL;
    E15FlagSlot* oldest = NULL;
    for (int i = 0; i < 32; i++) {
        E15FlagSlot& s = g_flagSlots[i];
        if (s.used && s.ptr == ptr) { s.stamp = ++g_flagSlotStamp; return &s; }
        if (!s.used && !freeS) freeS = &s;
        if (s.used && (!oldest || s.stamp < oldest->stamp)) oldest = &s;
    }
    if (!create) return NULL;
    E15FlagSlot* slot = freeS ? freeS : oldest;
    if (!slot) return NULL;
    if (slot->used && !slot->bad && slot->haveOrig && slot->applied != slot->orig) {
        write_u32((uintptr_t)slot->ptr + (uintptr_t)g_off_flags, slot->orig);
    }
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->ptr = ptr;
    slot->stamp = ++g_flagSlotStamp;
    return slot;
}

/* ============================================================
   WH DIAG: T0-T7 - flag (0x4000) chain diagnostics
   Logs: C:\zula\wh_diag.log. whForce=1 bypasses team/dead/version gates
   and writes EVERY entity EVERY frame (K4 counter logged).
   ============================================================ */
static uint32_t g_flagBit = E15_FLAG_BIT;    /* T4 may correct this */

static void wh_diag_log(const char* fmt, ...)
{
    char b[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    b[sizeof(b) - 1] = 0;
    char line[560];
    SYSTEMTIME t;
    GetLocalTime(&t);
    int n = snprintf(line, sizeof(line), "[%02d:%02d:%02d] %s\r\n",
                     (int)t.wHour, (int)t.wMinute, (int)t.wSecond, b);
    if (n <= 0) return;
    HANDLE h = CreateFileA("C:\\zula\\wh_diag.log", FILE_APPEND_DATA,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        WriteFile(h, line, (DWORD)n, &wr, NULL);
        CloseHandle(h);
    }
}

enum {
    WHD_IDLE = 0,
    WHD_T1 = 1,     /* read health: +0x34 x10 frames */
    WHD_T2 = 2,     /* write durability: write |0x4000, readback 0/1/5/30/60 */
    WHD_T3 = 3,     /* write path check (scratch + page protection) */
    WHD_T4 = 4,     /* single-bit scan on +0x34 */
    WHD_T5 = 5,     /* offset scan +0x00..+0x200 step 4 */
    WHD_DONE = 6
};

static bool g_whLoaded = false;
static bool g_whForce = false;      /* from cheat.ini whForce=1 */
static bool g_whEveryFrame = false; /* T2 fix: engine rewrites -> write every frame */
static int  g_whStop = 0;           /* 0 ok, 1 ver mismatch, 2 whMode != 1 */
static int  g_whState = WHD_IDLE;

static uint32_t g_whTarget = 0;     /* chosen enemy bot */
static uint32_t g_whModel = 0;
static int      g_whT1N = 0;
static uint32_t g_whT1[10];
static uint32_t g_whOrig = 0;
static int      g_whT2Stage = 0;    /* 0 = write+read0, 1 = frame wait */
static int      g_whFrame = 0;
static int      g_whRead0 = -1;
static int      g_whRead1 = -1;
static bool     g_whBitSeen = false;
static uint32_t g_whBitTry = 1;     /* T4 current single bit */
static int      g_whT4Phase = 0;    /* 0 write, 1 wait+oracle, 2 verify */
static uint32_t g_whT4Found = 0;
static uint32_t g_whScanOff = 0;    /* T5 current offset */
static int      g_whT5Phase = 0;
static ULONGLONG g_whT = 0;

static bool wh_diag_parse_ini_bool(const char* key)
{
    HANDLE h = CreateFileA("C:\\zula\\cheat.ini", GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    char buf[4096];
    memset(buf, 0, sizeof(buf));
    DWORD rd = 0;
    ReadFile(h, buf, sizeof(buf) - 1, &rd, NULL);
    CloseHandle(h);
    buf[sizeof(buf) - 1] = 0;
    size_t kl = strlen(key);
    char* p = buf;
    while (p && *p) {
        char* line = p;
        char* nl = strchr(p, '\n');
        if (nl) { *nl = 0; p = nl + 1; } else p = NULL;
        size_t l = strlen(line);
        while (l && (line[l-1] == '\r' || line[l-1] == ' ' || line[l-1] == '\t')) line[--l] = 0;
        if (strncmp(line, key, kl) == 0 && line[kl] == '=') {
            return atoi(line + kl + 1) != 0;
        }
    }
    return false;
}

static void wh_diag_load(void)
{
    if (g_whLoaded) return;
    g_whLoaded = true;
    g_whForce = wh_diag_parse_ini_bool("whForce");

    bool verOk = (g_ver_ok && cheat_ver_ok());
    wh_diag_log("[T0] whMode=%d teamMode=%d teamOff=0x%X teamConf=%d acknexVer=%s verGate=%s whForce=%d phase=%d",
                cfg.whMode, cfg.teamMode, g_off_team, g_teamConf,
                g_ver_ok ? "OK" : "MISMATCH",
                verOk ? "uyumlu" : "uyumsuz", g_whForce ? 1 : 0, g_phase);

    if (!verOk) {
        wh_diag_log("[T0] ver mismatch, yazma kapali");
        g_whStop = 1;
        return;
    }
    if (cfg.whMode != 1) {
        wh_diag_log("[T0] whMode yanlis (%d) -> DUR (menuden WH MODU=1 yap, kapi tekrar acilir)", cfg.whMode);
        g_whStop = 2;
        return;
    }
    if (!g_off_team || g_teamConf < 2) {
        wh_diag_log("[T0] teamOff/conf zayif -> teamMode=0 ile devam (filtre kapali)");
    }
    wh_diag_log("[T0] hazir: whForce=%s -> %s",
                g_whForce ? "1 (kapi yok say, her kare her entity)" : "0 (normal proof)",
                g_whForce ? "T1 basliyor" : "normal yol");
    if (g_whForce) g_whState = WHD_T1;
}

/* Per-frame T0 gate: re-opens automatically when cfg.whMode becomes 1
   (menu UI writes cfg in memory and file on close). */
static void wh_diag_gate(void)
{
    bool verOk = (g_ver_ok && cheat_ver_ok());
    if (!verOk) {
        if (g_whStop != 1) { g_whStop = 1; wh_diag_log("[T0] ver mismatch, yazma kapali"); }
        return;
    }
    if (g_whStop == 1) {
        g_whStop = 0;
        wh_diag_log("[T0] ver gate yeniden uyumlu");
    }
    if (cfg.whMode != 1) {
        if (g_whStop != 2) { g_whStop = 2; wh_diag_log("[T0] whMode yanlis (%d) -> DUR", cfg.whMode); }
        return;
    }
    if (g_whStop == 2) {
        g_whStop = 0;
        wh_diag_log("[T0] whMode=1 -> test devam");
        if (g_whForce && g_whState == WHD_IDLE) g_whState = WHD_T1;
    }
}

static uint32_t wh_read_flags(void)
{
    return lread32_silent((uintptr_t)g_whTarget + g_off_flags);
}

static bool wh_pick_target(void)
{
    if (g_whTarget) return true;
    for (int i = 0; i < g_entN; i++) {
        E15EntRec& e = g_ent[i];
        if (e.self || !e.isPlayer || !e.model) continue;
        if (e.cls != E15_CLASS_ENTITY_A && e.cls != E15_CLASS_ENTITY_B) continue;
        g_whTarget = e.ptr;
        g_whModel = e.model;
        wh_diag_log("[T6] hedef ptr=0x%08X model=0x%08X (render ptr karsilastirmasi icin)",
                    (unsigned)g_whTarget, (unsigned)g_whModel);
        return true;
    }
    return false;
}

static void wh_t1_tick(void)
{
    if (!wh_pick_target()) {
        static ULONGLONG lastN = 0;
        ULONGLONG now = GetTickCount64();
        if (!lastN || now - lastN >= 5000) {
            lastN = now;
            char names[256];
            names[0] = 0;
            int shown = 0;
            for (int i = 0; i < g_entN && shown < 5; i++) {
                E15EntRec& e = g_ent[i];
                if (e.self || e.cls != E15_CLASS_ENTITY_A && e.cls != E15_CLASS_ENTITY_B) continue;
                if (e.modelOk) shown++;
                char one[64];
                snprintf(one, sizeof(one), " %s[%s%s]", e.nameOk ? e.name : "?",
                         e.isPlayer ? "P" : "-", e.modelOk ? "M" : "-");
                if (strlen(names) + strlen(one) + 1 < sizeof(names)) strcat(names, one);
            }
            wh_diag_log("[T1] canli dusman botu yok - bekleniyor (entities=%d) ornekler:%s", g_entN, names);
        }
        return;
    }
    if (g_whT1N < 10) {
        uint32_t v = wh_read_flags();
        g_whT1[g_whT1N++] = v;
        wh_diag_log("[T1] +0x%X okuma %d/10 = 0x%08X", g_off_flags, g_whT1N, v);
        return;
    }
    bool allBad = true;
    for (int i = 0; i < 10; i++) {
        if (g_whT1[i] != 0u && g_whT1[i] != 0xFFFFFFFFu) { allBad = false; break; }
    }
    if (allBad) {
        wh_diag_log("[T1] 10/10 okuma 0/0xFFFFFFFF -> alan supheli -> T4");
        g_whState = WHD_T4;
        g_whBitTry = 1;
        g_whT4Phase = 0;
        g_whT = GetTickCount64();
        return;
    }
    uint32_t first = g_whT1[0];
    bool stable = true;
    for (int i = 1; i < 10; i++) if (g_whT1[i] != first) stable = false;
    g_whOrig = first;
    wh_diag_log("[T1] alan okunabilir stabil=0x%08X (sabit=%d) -> T2", g_whOrig, stable ? 1 : 0);
    g_whState = WHD_T2;
    g_whT2Stage = 0;
    g_whFrame = 0;
    g_whRead0 = -1;
    g_whRead1 = -1;
    g_whBitSeen = false;
}

static void wh_t2_tick(void)
{
    uint32_t addr = (uintptr_t)g_whTarget + g_off_flags;
    if (g_whT2Stage == 0) {
        uint32_t want = g_whOrig | E15_FLAG_BIT;
        bool ok = write_u32(addr, want);
        uint32_t rb = lread32_silent(addr);
        g_whRead0 = (int)rb;
        wh_diag_log("[T2] yaz orig|0x4000 = 0x%08X ok=%d ANINDA geri=0x%08X",
                    want, ok ? 1 : 0, rb);
        if (rb & E15_FLAG_BIT) g_whBitSeen = true;
        g_whT2Stage = 1;
        g_whFrame = 0;
        return;
    }
    g_whFrame++;
    if (g_whFrame == 1) {
        uint32_t rb = lread32_silent(addr);
        g_whRead1 = (int)rb;
        wh_diag_log("[T2] kare+1 geri=0x%08X", rb);
        if (rb & E15_FLAG_BIT) g_whBitSeen = true;
    } else if (g_whFrame == 5 || g_whFrame == 30) {
        uint32_t rb = lread32_silent(addr);
        wh_diag_log("[T2] kare+%d geri=0x%08X", g_whFrame, rb);
        if (rb & E15_FLAG_BIT) g_whBitSeen = true;
    }
    if (g_whFrame < 60) return;

    uint32_t rb60 = lread32_silent(addr);
    wh_diag_log("[T2] kare+60 geri=0x%08X", rb60);
    if (rb60 & E15_FLAG_BIT) g_whBitSeen = true;
    write_u32(addr, g_whOrig);   /* restore (bit integrity) */

    if (!g_whBitSeen) {
        wh_diag_log("[T2] 0x4000 biti HIC geri okunmadi -> yazma yere dusmuyor -> T3+T6");
        g_whState = WHD_T3;
        return;
    }
    if ((g_whRead0 & (int)E15_FLAG_BIT) && !(g_whRead1 & (int)E15_FLAG_BIT)) {
        wh_diag_log("[T2] bit 1 karede kayboldu -> MOTOR GERI YAZIYOR -> cozum: her kare yaz");
        g_whEveryFrame = true;
        wh_diag_log("[T2] change-only kurali gecersiz; her kare yazim aktif");
        g_whState = WHD_DONE;
        return;
    }
    wh_diag_log("[T2] bit 60 kare duruyor -> gorsel onay isteniyor (proof_reply.txt: 1=gorunur 0=gorunmez)");
    proof_oracle_clear();
    proof_oracle_prompt("T2", g_whTarget, g_off_flags, g_whOrig, g_whOrig | E15_FLAG_BIT);
    g_whT = GetTickCount64();
    g_whState = WHD_T4;
    g_whT4Phase = 3;         /* phase 3 = T2 oracle poll */
}

static void wh_t3_tick(void)
{
    wh_diag_log("[T3] yazma yolu: esp_e15 in-process (VirtualProtect+memcpy). Driver IOCTL kullanilmiyor.");
    static uint32_t scratch[2];
    uint32_t before = 0x5A55C41Au;
    scratch[0] = 0;
    bool ok = write_mem((uintptr_t)&scratch[0], &before, 4);
    uint32_t after = scratch[0];
    wh_diag_log("[T3] scratch yazma ok=%d geri=0x%08X beklenen=0x%08X -> yol %s",
                ok ? 1 : 0, after, before, (ok && after == before) ? "SAGLAM" : "BOZUK");
    MEMORY_BASIC_INFORMATION mbi;
    memset(&mbi, 0, sizeof(mbi));
    if (VirtualQuery((LPCVOID)((uintptr_t)g_whTarget + g_off_flags), &mbi, sizeof(mbi))) {
        wh_diag_log("[T3] hedef sayfa koruma=0x%X durum=0x%X bolge=0x%llX",
                    mbi.Protect, mbi.State, (unsigned long long)(uintptr_t)mbi.BaseAddress);
    }
    wh_diag_log("[T6] bizim ptr=0x%08X model=0x%08X - repo render ptr ile karsilastir (0x513 dizisi vs liste dugumu)",
                (unsigned)g_whTarget, (unsigned)g_whModel);
    wh_diag_log("[T7] sonraki adim: repo DLL tek basina enjekte et (bizim cheat kapali) ve ghost oluyor mu bak.");
    g_whState = WHD_DONE;
}

static void wh_t4_tick(void)
{
    uint32_t addr = (uintptr_t)g_whTarget + g_off_flags;
    ULONGLONG now = GetTickCount64();

    if (g_whT4Phase == 3) {
        /* keep the flag applied while the human observes */
        uint32_t cur = lread32_silent(addr);
        if (!(cur & E15_FLAG_BIT)) write_u32(addr, cur | E15_FLAG_BIT);
        /* T2 visual oracle poll */
        int rep = proof_oracle_read();
        if (rep == 1) {
            wh_diag_log("[T2] gorsel onay: bot gorunur -> 0x4000 CALISIYOR (KANITLI)");
            proof_oracle_clear();
            g_whState = WHD_DONE;
            return;
        }
        if (rep == 2) {
            wh_diag_log("[T2] gorsel onay: gorunmuyor -> alan/bit yanlis -> T4 bit taramasi");
            write_u32(addr, g_whOrig);   /* clear */
            proof_oracle_clear();
            g_whState = WHD_T4;
            g_whT4Phase = 0;
            g_whBitTry = 1;
            return;
        }
        if (now - g_whT >= 60000) {
            wh_diag_log("[T2] gorsel onay yaniti yok (60sn) -> fail-closed -> T4 bit taramasi");
            write_u32(addr, g_whOrig);   /* clear */
            proof_oracle_clear();
            g_whState = WHD_T4;
            g_whT4Phase = 0;
            g_whBitTry = 1;
            return;
        }
        static ULONGLONG lastP = 0;
        if (!lastP || now - lastP >= 5000) {
            lastP = now;
            wh_diag_log("[T2] gorsel onay bekleniyor (proof_reply.txt: 1=gorunur 0=gorunmez)");
        }
        return;
    }

    if (g_whT4Phase == 0) {
        if (g_whBitTry == 0u || g_whBitTry == E15_FLAG_BIT) {
            /* skip 0; also we already know 0x4000 alone does not show */
            g_whBitTry <<= 1;
            if (g_whBitTry == 0u) { g_whBitTry = 1; }
            /* advance past 0x4000 without testing again */
            if (g_whBitTry == E15_FLAG_BIT) { g_whBitTry <<= 1; if (!g_whBitTry) g_whBitTry = 1; }
        }
        uint32_t orig = lread32_silent(addr);
        g_whOrig = orig;
        uint32_t want = orig | g_whBitTry;
        write_u32(addr, want);
        proof_oracle_clear();
        proof_oracle_prompt("T4", g_whTarget, g_off_flags, orig, want);
        wh_diag_log("[T4] bit dene=0x%08X (orig=0x%08X) -> gorsel onay bekleniyor", g_whBitTry, orig);
        g_whT = now;
        g_whT4Phase = 1;
        return;
    }
    if (g_whT4Phase == 1) {
        if (now - g_whT < 300) return;
        int rep = proof_oracle_read();
        write_u32(addr, g_whOrig);   /* restore */
        if (rep == 1) {
            g_whT4Found = g_whBitTry;
            wh_diag_log("[T4] GORUNEN BIT bulundu: 0x%08X", g_whBitTry);
            proof_oracle_clear();
            /* verify bit alone */
            uint32_t orig = lread32_silent(addr);
            write_u32(addr, orig | g_whT4Found);
            proof_oracle_prompt("T4b", g_whTarget, g_off_flags, orig, orig | g_whT4Found);
            wh_diag_log("[T4] dogrulama: bit 0x%08X tek basina deneniyor", g_whT4Found);
            g_whT = now;
            g_whT4Phase = 2;
            return;
        }
        /* timeout or not visible -> next bit */
        g_whBitTry <<= 1;
        if (g_whBitTry == 0u) {
            wh_diag_log("[T4] tum bitler denendi (1..0x80000000), gorunen yok -> T5 alan taramasi");
            g_whState = WHD_T5;
            g_whScanOff = 0;
            g_whT5Phase = 0;
            return;
        }
        g_whT4Phase = 0;
        return;
    }
    if (g_whT4Phase == 2) {
        if (now - g_whT < 300) return;
        int rep = proof_oracle_read();
        uint32_t orig = lread32_silent(addr);
        write_u32(addr, orig);
        if (rep == 1) {
            wh_diag_log("[T4] bit 0x%08X TEK BASINA calisiyor -> 0x4000 varsayimi duzeltildi", g_whT4Found);
            g_flagBit = g_whT4Found;
        } else {
            /* combination check: bit + 0x4000 */
            write_u32(addr, orig | g_whT4Found | E15_FLAG_BIT);
            proof_oracle_prompt("T4c", g_whTarget, g_off_flags, orig, orig | g_whT4Found | E15_FLAG_BIT);
            wh_diag_log("[T4] bit tek basina calismadi -> kombinasyon 0x%08X|0x4000 deneniyor", g_whT4Found);
            g_whT = now;
            g_whT4Phase = 4;
            return;
        }
        proof_oracle_clear();
        wh_diag_log("[T4] duzeltilen bayrak biti=0x%08X -> DONE", g_flagBit);
        g_whState = WHD_DONE;
        return;
    }
    if (g_whT4Phase == 4) {
        if (now - g_whT < 300) return;
        int rep = proof_oracle_read();
        uint32_t orig = lread32_silent(addr);
        write_u32(addr, orig);
        if (rep == 1) {
            wh_diag_log("[T4] kombinasyon 0x%08X|0x4000 calisiyor -> bayrak=0x%08X", g_whT4Found, g_whT4Found | E15_FLAG_BIT);
            g_flagBit = g_whT4Found | E15_FLAG_BIT;
        } else {
            wh_diag_log("[T4] kombinasyon da calismadi -> bit 0x%08X kabul (yalnizca taramada gorundu)", g_whT4Found);
            g_flagBit = g_whT4Found;
        }
        proof_oracle_clear();
        wh_diag_log("[T4] duzeltilen bayrak biti=0x%08X -> DONE", g_flagBit);
        g_whState = WHD_DONE;
        return;
    }
}

static void wh_t5_tick(void)
{
    uint32_t addr = (uintptr_t)g_whTarget;
    ULONGLONG now = GetTickCount64();
    if (g_whT5Phase == 0) {
        if (g_whScanOff > 0x200u) {
            wh_diag_log("[T5] +0x00..+0x200 tarandi, gorunen offset yok -> T6/T7 insan dogrulamasi gerek");
            wh_diag_log("[T6] bizim ptr=0x%08X model=0x%08X", (unsigned)g_whTarget, (unsigned)g_whModel);
            wh_diag_log("[T7] repo DLL tek basina enjekte et ve karsilastir");
            g_whState = WHD_DONE;
            return;
        }
        uint32_t off = g_whScanOff;
        uint32_t orig = lread32_silent(addr + off);
        if (orig == 0u || orig == 0xFFFFFFFFu) {
            g_whScanOff += 4;
            return;
        }
        uint32_t want = orig | E15_FLAG_BIT;
        write_u32(addr + off, want);
        proof_oracle_clear();
        proof_oracle_prompt("T5", g_whTarget, off, orig, want);
        wh_diag_log("[T5] offset dene=0x%X (orig=0x%08X) -> gorsel onay", off, orig);
        g_whT = now;
        g_whT5Phase = 1;
        return;
    }
    if (g_whT5Phase == 1) {
        if (now - g_whT < 300) return;
        int rep = proof_oracle_read();
        uint32_t off = g_whScanOff;
        write_u32(addr + off, lread32_silent(addr + off) & ~E15_FLAG_BIT);  /* restore */
        if (rep == 1) {
            wh_diag_log("[T5] found by scan offset=0x%X", off);
            g_off_flags = off;
            /* re-run T2 at the found offset */
            g_whOrig = lread32_silent(addr + off);
            wh_diag_log("[T5] bulunan offsette T2 tekrar ediliyor (orig=0x%08X)", g_whOrig);
            g_whState = WHD_T2;
            g_whT2Stage = 0;
            g_whFrame = 0;
            g_whRead0 = -1;
            g_whRead1 = -1;
            g_whBitSeen = false;
            return;
        }
        g_whScanOff += 4;
        g_whT5Phase = 0;
        return;
    }
}

static void wh_diag_tick(void)
{
    switch (g_whState) {
    case WHD_T1: wh_t1_tick(); break;
    case WHD_T2: wh_t2_tick(); break;
    case WHD_T3: wh_t3_tick(); break;
    case WHD_T4: wh_t4_tick(); break;
    case WHD_T5: wh_t5_tick(); break;
    case WHD_DONE: {
        static bool s_done = false;
        if (!s_done) {
            s_done = true;
            wh_diag_log("[DONE] whForce=%d everyFrame=%d flagBit=0x%08X -> final write loop aktif",
                        g_whForce ? 1 : 0, g_whEveryFrame ? 1 : 0, g_flagBit);
        }
        break;
    }
    default: break;
    }
}

static void wh_force_write_all(void)
{
    int writes = 0;
    for (int i = 0; i < g_entN; i++) {
        E15EntRec& e = g_ent[i];
        if (e.self || !e.isPlayer || !e.model) continue;
        if (e.cls != E15_CLASS_ENTITY_A && e.cls != E15_CLASS_ENTITY_B) continue;
        uint32_t cur = lread32_silent((uintptr_t)e.ptr + g_off_flags);
        uint32_t want = cur | g_flagBit;
        /* whForce: write EVERY frame (diag proved the field decays over
           seconds: 0x4220 -> 0x220 -> 0x0). Do not skip when bit is set. */
        if (write_u32((uintptr_t)e.ptr + g_off_flags, want)) writes++;
        /* secondary target: character/model data struct (entity+0x260) same
           offset - bounded, evidence-guided (renderer may read model flags) */
        uint32_t mcur = lread32_silent((uintptr_t)e.model + g_off_flags);
        uint32_t mwant = mcur | g_flagBit;
        if (write_u32((uintptr_t)e.model + g_off_flags, mwant)) writes++;
    }
    static ULONGLONG lastC = 0;
    ULONGLONG now = GetTickCount64();
    if (!lastC || now - lastC >= 5000) {
        lastC = now;
        wh_diag_log("[WH] kare yazma sayisi=%d (entity=%d) bit=0x%08X", writes, g_entN, g_flagBit);
    }
}

static void flags_tick(void)
{
    flag_lock_init();
    wh_diag_load();
    wh_diag_gate();
    bool verOk = (g_ver_ok && cheat_ver_ok());

    if (g_whStop) return;

    /* whForce path: diag owns writes during T1-T5, then every-frame loop */
    if (g_whForce) {
        if (g_whState >= WHD_T1 && g_whState <= WHD_T5) {
            wh_diag_tick();
        } else if (g_whState == WHD_DONE) {
            wh_force_write_all();
        }
        return;
    }

    if (g_phase < 7 || cfg.whMode == 0 || !verOk) {
        if (g_flagTableUsed) {
            EnterCriticalSection(&g_flagCs);
            flag_restore_table_locked(cfg.whMode == 0 ? "whMode 0" : "ver/mode");
            LeaveCriticalSection(&g_flagCs);
        }
        return;
    }
    if (!g_flagProven) {
        proof_tick();
        return;
    }
    if (g_flagStop) return;
    if (!g_off_flags) return;

    EnterCriticalSection(&g_flagCs);
    for (int i = 0; i < g_entN; i++) {
        E15EntRec& e = g_ent[i];
        if (e.self || !e.isPlayer || !e.model) continue;
        if (e.cls != E15_CLASS_ENTITY_A && e.cls != E15_CLASS_ENTITY_B) continue;
        E15FlagSlot* s = flag_slot_find(e.ptr, true);
        if (!s) continue;
        if (s->bad) continue;
        if (!s->haveOrig) {
            uint32_t orig = 0;
            if (!lread32((uintptr_t)e.ptr + g_off_flags, &orig)) continue;
            if (orig == 0u || orig == 0xFFFFFFFFu) {
                s->bad = true;
                g_flagSuspicious++;
                e15_log("[E15][FLAG] suspicious orig=0x%08X ptr=0x%08X (%d/3)",
                        orig, (unsigned)e.ptr, g_flagSuspicious);
                if (g_flagSuspicious >= 3) {
                    e15_log("[E15][FLAG] 3 supheli -> bayrak yazimi durduruldu");
                    g_flagStop = true;
                    flag_restore_table_locked("suspicious");
                    break;
                }
                continue;
            }
            s->orig = orig;
            s->applied = orig;
            s->haveOrig = true;
            g_flagTableUsed = true;
        }
        int state = E15_ST_ALIVE;
        E15Trk* t = trk_find(e.ptr, false);
        if (t) state = t->state;
        bool wantSet;
        if (state == E15_ST_DEAD) wantSet = false;
        else if (state == E15_ST_RESPAWNING) wantSet = true;
        else if (cfg.teamMode == 0) wantSet = true;
        else if (!g_teamResolved) wantSet = true;
        else if (cfg.teamMode == 2) wantSet = (e.kind == 2); /* sadece kendi takim */
        else if (e.kind == 2) wantSet = false;               /* mode 1: kendi takim gizli */
        else wantSet = true;                                 /* dusman + notr acik */
        uint32_t want = wantSet ? (s->orig | g_flagBit)
                                : (s->orig & ~g_flagBit);
        if (!e.flagsOk || e.flags != want) {
            if (write_u32((uintptr_t)e.ptr + g_off_flags, want)) {
                s->applied = want;
                g_flagTableUsed = true;
            } else {
                e15_log("[E15][FLAG] write fail ptr=0x%08X", (unsigned)e.ptr);
            }
        } else {
            s->applied = want;
        }
    }
    LeaveCriticalSection(&g_flagCs);
}

/* ---------------- aim (only view+0x34 pan / +0x38 tilt writes) ---------------- */
static bool aim_wrap_pi(float* v)
{
    if (!v || !isfinite(*v)) return false;
    const float PI = 3.14159265358979f;
    const float TWO = 6.283185307179586f;
    float a = fmodf(*v + PI, TWO);
    if (a < 0.f) a += TWO;
    *v = a - PI;
    return isfinite(*v);
}

static uintptr_t aim_resolve_view(void)
{
    if (!g_base) return 0;
    static uint32_t lastView = 0;
    uint32_t v = lread32_silent(g_base + E15_ACTIVEVIEW_RVA);
    if (view_ptr_ok(v)) { lastView = v; return (uintptr_t)v; }
    v = lread32_silent(g_base + E15_RENDERVIEW_RVA);
    if (view_ptr_ok(v)) { lastView = v; return (uintptr_t)v; }
    v = lread32_silent(g_base + E15_CAMERA_RVA);
    if (v >= 0x10000u && (v & 3u) == 0u) {
        uint32_t nx = lread32_silent((uintptr_t)v + 4u);
        if (view_ptr_ok(nx)) { lastView = nx; return (uintptr_t)nx; }
    }
    if (lastView && view_ptr_ok(lastView)) return (uintptr_t)lastView;
    return 0;
}

static bool aim_read_pan_tilt(uintptr_t view, float* pan, float* tilt)
{
    if (!view || !pan || !tilt) return false;
    int32_t pi = 0, ti = 0;
    if (!lread(view + 0x34u, &pi, 4) || !lread(view + 0x38u, &ti, 4)) return false;
    if (pi == (int32_t)0x80000000 || ti == (int32_t)0x80000000) return false;
    float p = (float)pi / 65536.f;
    float t = (float)ti / 65536.f;
    if (!isfinite(p) || !isfinite(t) || fabsf(t) > 2.0f) return false;
    *pan = p; *tilt = t;
    return true;
}

static void aim_tick(const float mvp[16], bool matOk, float vw, float vh)
{
    (void)mvp;
    static bool keyPrev = false;
    static bool toggleOn = false;
    if (!g_base || !g_ver_ok || !cheat_ver_ok()) return;
    int key = cfg.aimKey;
    bool keyDown = false;
    if (key > 0 && key <= 0xFE) keyDown = (GetAsyncKeyState(key) & 0x8000) != 0;
    bool menu = (g_open != false);
    if (!cfg.aim || menu) toggleOn = false;
    else if (cfg.aimKeyMode == 1) {
        if (keyDown && !keyPrev) toggleOn = !toggleOn;
    } else toggleOn = false;
    bool active = cfg.aim && !menu &&
                  ((cfg.aimKeyMode == 1) ? toggleOn : keyDown);
    keyPrev = keyDown;
    /* S4b fix: candidate scan runs whenever aim is enabled and the menu is
       closed (not only while the key is held). The camera write below is still
       gated by `active` (aim key). */
    if (!cfg.aim || menu || !matOk) { g_e15_aim_target_ok = 0; g_e15_stat_aim = 0; return; }

    uintptr_t view = aim_resolve_view();
    float panCur = 0.f, tiltCur = 0.f;
    bool viewOk = (view != 0) && aim_read_pan_tilt(view, &panCur, &tiltCur);

    /* forward from matView ptr */
    float fwd[3] = { 0, 0, 1 };
    if (g_ev) {
        uint32_t mv = lread32_silent(g_ev + E15_EV_MATVIEW);
        float V[16];
        if (mv && lread((uintptr_t)mv, V, sizeof(V))) {
            float fx = V[2], fy = V[6], fz = V[10];
            float L = sqrtf(fx * fx + fy * fy + fz * fz);
            if (isfinite(L) && L > 1e-4f) {
                fwd[0] = fx / L; fwd[1] = fy / L; fwd[2] = fz / L;
            }
        }
    }
    float focal = 1.f;
    if (g_ev) {
        uint32_t mp = lread32_silent(g_ev + E15_EV_MATPROJ);
        float P[16];
        if (mp && lread((uintptr_t)mp, P, sizeof(P)) && isfinite(P[5]) &&
            P[5] > 0.2f && P[5] < 12.f) {
            focal = P[5] * vh * 0.5f;
        }
    }
    if (!(focal > 1.f)) focal = 1.f;
    /* FOV: menu/ini fov (1..30) -> ekran yaricapi px (8 -> 120 px) */
    float fovPx = e15_clampf(cfg.fov * 15.f, 15.f, 450.f);
    g_aimFovPx = fovPx;
    float fovRad = atan2f(fovPx, focal);
    float maxDistU = cfg.aimMaxDist;
    if (!isfinite(maxDistU) || maxDistU <= 0.f) maxDistU = 200.f;
    maxDistU *= E15_UNITS_PER_M;
    if (maxDistU < 5.f) maxDistU = 5.f;

    int bestIdx = -1;
    float bestAng = 1.e9f;
    float bestPt[3] = { 0, 0, 0 };
    int candidates = 0;
    for (int i = 0; i < g_entN; i++) {
        E15EntRec& e = g_ent[i];
        if (e.self || !e.isPlayer || !e.model || !e.posOk || e.zeroPos) continue;
        /* aimbot takim filtresi ESP'den AYRI (aimMode: 0=herkes, 1=dusman) */
        if (cfg.aimMode == 1 && (!g_teamResolved || e.kind != 1)) continue;
        E15Trk* t = trk_find(e.ptr, false);
        if (!t || t->state != E15_ST_ALIVE) continue;
        if (cfg.aimVis && t && t->vis != 1) continue;
        float wh = (t && t->lastWorldH > 0.f) ? t->lastWorldH : 0.f;
        /* Hedef nokta: aimPart 0=Kafa, 1=Govde (tek nokta) */
        int i0 = (cfg.aimPart == 1) ? 1 : 0;
        int i1 = i0;
        for (int pi = i0; pi <= i1; pi++) {
            float tp[3] = { e.p[0], e.p[1], e.p[2] };
            if (pi == 1 && wh > 0.f) tp[1] -= wh * 0.35f;
            float dx = tp[0] - g_camEsp[0];
            float dy = tp[1] - g_camEsp[1];
            float dz = tp[2] - g_camEsp[2];
            float d = sqrtf(dx * dx + dy * dy + dz * dz);
            if (!isfinite(d) || d < 5.f || d > maxDistU) continue;
            float cs = (fwd[0] * dx + fwd[1] * dy + fwd[2] * dz) / d;
            if (cs > 1.f) cs = 1.f;
            if (cs < -1.f) cs = -1.f;
            float ang = acosf(cs);
            if (!isfinite(ang)) continue;
            candidates++;
            if (ang <= fovRad && ang < bestAng) {
                bestAng = ang;
                bestIdx = i;
                bestPt[0] = tp[0]; bestPt[1] = tp[1]; bestPt[2] = tp[2];
            }
        }
    }
    g_e15_stat_aim = candidates;
    g_e15_stat_aim_r = fovRad;
    if (bestIdx < 0) { g_e15_aim_target_ok = 0; return; }
    g_e15_aim_target_ok = 1;
    if (!active || !viewOk) return;   /* scan-only unless key held + view ok */

    float dx = bestPt[0] - g_camEsp[0];
    float dy = bestPt[1] - g_camEsp[1];
    float dz = bestPt[2] - g_camEsp[2];
    float d = sqrtf(dx * dx + dy * dy + dz * dz);
    if (!isfinite(d) || d < 1e-4f) return;
    float panT = atan2f(dz, dx);
    aim_wrap_pi(&panT);
    float uy = dy / d;
    if (uy > 1.f) uy = 1.f;
    if (uy < -1.f) uy = -1.f;
    float tiltT = -asinf(uy);
    if (tiltT > 1.45f) tiltT = 1.45f;
    if (tiltT < -1.45f) tiltT = -1.45f;

    /* Yumusatma: aimSmoothVal 1..10 (1 = kapali -> aninda otur, buyuk = yavas).
       Kare hizindan bagimsiz: k = 1-(1-1/f)^(dt*60); asimptot 0.15 derece;
       tek karede en fazla 25 derece adim. */
    {
        float f = (float)cfg.aimSmoothVal;
        if (f < 1.f) f = 1.f;
        if (f > 10.f) f = 10.f;
        float dt = ImGui::GetIO().DeltaTime;
        if (dt < 0.f) dt = 0.f;
        if (dt > 0.05f) dt = 0.05f;
        float dp = panT - panCur;
        aim_wrap_pi(&dp);
        float dtilt = tiltT - tiltCur;
        if (f > 1.f) {
            float k = 1.f - powf(1.f - 1.f / f, dt * 60.f);
            if (k > 1.f) k = 1.f;
            if (k < 0.f) k = 0.f;
            const float SNAP = 0.15f * 3.14159265f / 180.f;  /* asimptotu kes */
            const float STEP = 25.f * 3.14159265f / 180.f;   /* kare basina max */
            if (fabsf(dp) < SNAP) dp = 0.f;
            else { dp *= k; if (dp > STEP) dp = STEP; if (dp < -STEP) dp = -STEP; }
            if (fabsf(dtilt) < SNAP) dtilt = 0.f;
            else { dtilt *= k; if (dtilt > STEP) dtilt = STEP; if (dtilt < -STEP) dtilt = -STEP; }
        }
        panT = panCur + dp;
        tiltT = tiltCur + dtilt;
    }
    int32_t panI = (int32_t)lroundf(panT * 65536.f);
    int32_t tiltI = (int32_t)lroundf(tiltT * 65536.f);
    write_u32(view + 0x34u, (uint32_t)panI);
    write_u32(view + 0x38u, (uint32_t)tiltI);
}

/* ---------------- frame orchestration + exports ---------------- */
static ULONGLONG g_perfWin = 0;
static int g_perfFrames = 0;
static double g_perfMsSum = 0.0;
static double g_perfMsMax = 0.0;
static ULONGLONG g_perfSec = 0;
static LONG g_readsPrev = 0;
static LONG g_perfEngPrev = 0;
static LONG g_perfLinePrev = 0;
static LONG g_perfWritePrev = 0;
static int  g_perfDrawnSum = 0;
static double g_t_vp = 0.0, g_t_mat = 0.0, g_t_gather = 0.0, g_t_team = 0.0;
static double g_t_cam = 0.0, g_t_track = 0.0, g_t_proc = 0.0;

/* ---------------- selfcheck counters (Local\zula_self) ---------------- */
static HANDLE  g_selfH = NULL;
static SelfCtl* g_self = NULL;
static uint32_t g_selfBoxFrames = 0;
static uint32_t g_selfBoxCount = 0;
static uint32_t g_selfAimOkFrames = 0;
static uint32_t g_selfAimFovFrames = 0;

static void self_publish(void)
{
    if (!g_self) {
        if (g_selfH) return;   /* once failed: do not retry every frame */
        g_selfH = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, SELFCTL_NAME);
        if (!g_selfH) {
            g_selfH = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL,
                                         PAGE_READWRITE, 0, sizeof(SelfCtl),
                                         SELFCTL_NAME);
            if (!g_selfH) return;
        }
        g_self = (SelfCtl*)MapViewOfFile(g_selfH, FILE_MAP_ALL_ACCESS, 0, 0,
                                         sizeof(SelfCtl));
        if (!g_self) { CloseHandle(g_selfH); g_selfH = NULL; return; }
        g_self->magic = SELFCTL_MAGIC;
        g_self->ver   = SELFCTL_VER;
        g_self->pid   = (uint32_t)GetCurrentProcessId();
        g_self->acknexBase = g_base;
    }
    g_self->frameCount++;
    g_self->espTick++;
    g_self->drawnLast  = (uint32_t)g_e15_drawn;
    g_self->entLast    = (uint32_t)g_entN;
    g_self->boxFrames  = g_selfBoxFrames;
    g_self->boxCountSum = g_selfBoxCount;
    g_self->boxHSum    = (float)g_selfBoxHSum;
    g_self->aimOkFrames = g_selfAimOkFrames;
    g_self->aimFovFrames = g_selfAimFovFrames;
    g_self->aimCandLast = (uint32_t)g_e15_stat_aim;
    g_self->localPtr   = g_localPtr;
    g_self->whWrites   = (uint32_t)g_e15_writes;
}

void esp_e15_frame(void)
{
    double t0 = e15_now_us();
    g_pt_total_us = 0.0;
    g_pt_read_us = 0.0;
    g_pt_sample_us = 0.0;
    g_pt_project_us = 0.0;
    g_pt_draw_us = 0.0;
    g_pt_log_us = 0.0;

    if (!g_init_done) e15_init_once();
    g_e15_stat_proj = g_e15_stat_box = g_e15_stat_fill = g_e15_stat_snap = 0;
    g_e15_stat_name = g_e15_stat_dist = g_e15_stat_hp = g_e15_stat_hp_valid = 0;
    g_e15_stat_dot = g_e15_stat_head = g_e15_stat_shadow = g_e15_stat_dash = 0;
    g_e15_stat_team = g_e15_stat_enemy = g_e15_stat_unk = g_e15_stat_noviz = 0;
    g_e15_stat_circle = g_e15_stat_cross = g_e15_stat_mono = 0;
    g_e15_stat_weapon = g_e15_stat_arrow = g_e15_stat_aim = 0;
    g_e15_stat_aim_circle = g_e15_stat_filt_enemy = g_e15_stat_filt_team = 0;
    g_e15_stat_filt_self = g_e15_stat_visfade = g_e15_stat_behind = 0;
    g_e15_stat_hud = g_e15_stat_hidemenu = 0;
    g_e15_stat_cross_len = g_e15_stat_cross_gap = 0.f;
    g_e15_stat_circle_r = 0.f;
    g_aimFovPx = 0.f;
    g_e15_drawn = 0;
    if (!g_init_done) return;

    if (!g_ver_ok && cheat_ver_ok()) {
        g_ver_ok = true;
        e15_log("[E15] ver OK (late check)");
    }
    g_frameNo++;
    g_nowMs = GetTickCount64();

    float vx = 0.f, vy = 0.f, vw = 0.f, vh = 0.f;
    double tvp = e15_now_us();
    esp_e15_get_viewport(&vx, &vy, &vw, &vh);
    g_t_vp = e15_now_us() - tvp;
    if (cfg.hideEspMenu && g_open) g_e15_stat_hidemenu = 1;

    float m[16];
    double tmat = e15_now_us();
    bool matOk = read_mat_viewproj(m);
    g_t_mat = e15_now_us() - tmat;
    bool skipFrame = g_devResetFlag;
    if (g_devResetFlag) g_devResetFlag = false;

    double tg = e15_now_us();
    gather_entities();
    g_t_gather = e15_now_us() - tg;
    g_e15_nodes = g_entN;

    double tteam = e15_now_us();
    team_update();
    g_t_team = e15_now_us() - tteam;

    g_camOk = false;
    double tcam = e15_now_us();
    if (g_base && g_ev) {
        float cp[3];
        if (lread((uintptr_t)(g_base + E15_CAMPOS_RVA), cp, sizeof(cp)) &&
            isfinite(cp[0]) && isfinite(cp[1]) && isfinite(cp[2])) {
            g_camEsp[0] = cp[0];
            g_camEsp[1] = cp[2];
            g_camEsp[2] = cp[1];
            g_camOk = true;
        }
    }
    g_t_cam = e15_now_us() - tcam;
    g_pt_read_us = e15_now_us() - t0;

    double ttrack = e15_now_us();
    for (int i = 0; i < g_entN; i++) {
        E15EntRec& e = g_ent[i];
        if (!e.model) continue;
        E15Trk* t = trk_find(e.ptr, true);
        if (t) trk_update_state(t, e);
    }
    g_t_track = e15_now_us() - ttrack;

    double tproc = e15_now_us();
    if (!skipFrame && matOk && (cfg.esp || cfg.aim || cfg.whMode > 0)) {
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        bool allowDraw = cfg.esp && !(cfg.hideEspMenu && g_open);
        for (int i = 0; i < g_entN; i++) {
            process_entity(g_ent[i], m, vx, vy, vw, vh, dl, allowDraw);
        }
    }
    g_t_proc = e15_now_us() - tproc;

    flags_tick();
    aim_tick(m, matOk && !skipFrame, vw, vh);

    /* FOV cemberi: aimbot acikken her zaman (menu acikken gizli) */
    if (cfg.aim && cfg.aimFovCircle && !g_open && g_aimFovPx > 1.f) {
        ImDrawList* fdl = ImGui::GetForegroundDrawList();
        if (fdl) {
            fdl->AddCircle(ImVec2(vx + vw * 0.5f, vy + vh * 0.5f), g_aimFovPx,
                           IM_COL32(232, 232, 234, 130), 48, 1.5f);
            g_e15_stat_aim_circle++;
        }
    }

    g_pt_total_us = e15_now_us() - t0;
    g_e15_last_ms = (float)(g_pt_total_us / 1000.0);

    /* D2.5: adaptive sample budget (restore after 3 consecutive low frames). */
    if (g_pt_total_us > 4000.0 && g_adaptMult > 0.5f) {
        g_adaptMult = 0.5f;
        g_adaptLow = 0;
    } else if (g_pt_total_us < 2000.0) {
        if (g_adaptMult < 1.0f) {
            if (++g_adaptLow >= 3) { g_adaptMult = 1.0f; g_adaptLow = 0; }
        }
    } else {
        g_adaptLow = 0;
    }

    g_perfFrames++;
    g_perfMsSum += g_pt_total_us / 1000.0;
    if (g_pt_total_us / 1000.0 > g_perfMsMax) g_perfMsMax = g_pt_total_us / 1000.0;
    g_perfDrawnSum += g_e15_drawn;

    ULONGLONG now = g_nowMs;
    if (!g_perfWin) { g_perfWin = now; g_perfSec = now; g_readsPrev = g_e15_reads;
                      g_perfEngPrev = g_ctr_eng_calls; g_perfLinePrev = g_ctr_log_lines;
                      g_perfWritePrev = g_e15_writes; }
    if (now - g_perfSec >= 1000) {
        LONG r = g_e15_reads;
        g_e15_reads_s = (int)(r - g_readsPrev);
        g_readsPrev = r;
        g_perfSec = now;
    }
    if (now - g_perfWin >= 5000 && g_perfFrames > 0) {
        double avg = g_perfMsSum / (double)g_perfFrames;
        LONG eng = g_ctr_eng_calls - g_perfEngPrev;
        LONG lines = g_ctr_log_lines - g_perfLinePrev;
        LONG writes = g_e15_writes - g_perfWritePrev;
        e15_log("[E15][PERF] frames=%d avg=%.2fms max=%.2fms reads_s=%d "
                "ioctl/f=%.1f eng/f=%.1f log/f=%.2f drawn/f=%.1f writes/f=%.2f "
                "read=%.0fus sample=%.0fus proj=%.0fus draw=%.0fus log=%.0fus total=%.0fus "
                "vp=%.0f mat=%.0f gather=%.0f team=%.0f cam=%.0f track=%.0f proc=%.0f",
                g_perfFrames, avg, g_perfMsMax, g_e15_reads_s,
                (double)g_e15_reads_s / (double)g_perfFrames,
                (double)eng / (double)g_perfFrames,
                (double)lines / (double)g_perfFrames,
                (double)g_perfDrawnSum / (double)g_perfFrames,
                (double)writes / (double)g_perfFrames,
                g_pt_read_us, g_pt_sample_us, g_pt_project_us,
                g_pt_draw_us, g_pt_log_us, g_pt_total_us,
                g_t_vp, g_t_mat, g_t_gather, g_t_team, g_t_cam, g_t_track, g_t_proc);
        g_perfWin = now;
        g_perfFrames = 0;
        g_perfMsSum = 0.0;
        g_perfMsMax = 0.0;
        g_perfEngPrev = g_ctr_eng_calls;
        g_perfLinePrev = g_ctr_log_lines;
        g_perfWritePrev = g_e15_writes;
        g_perfDrawnSum = 0;
    }

    /* selfcheck counters (Local\zula_self) */
    if (g_e15_drawn > 0) g_selfBoxFrames++;
    g_selfBoxCount += (uint32_t)g_e15_drawn;
    if (cfg.aim) {
        if (g_e15_stat_aim > 0) g_selfAimFovFrames++;
        if (g_e15_aim_target_ok) g_selfAimOkFrames++;
    }
    self_publish();
}

void esp_e15_device_reset(void)
{
    g_devResetFlag = true;
    g_lastV2sCheck = 0;
    static ULONGLONG lastLog = 0;
    ULONGLONG now = GetTickCount64();
    if (!lastLog || now - lastLog > 2000) {
        lastLog = now;
        e15_log("[E15] device reset -> kare atlandi");
    }
}

void esp_e15_restore_all(void)
{
    flag_lock_init();
    EnterCriticalSection(&g_flagCs);
    flag_restore_table_locked("restore_all");
    LeaveCriticalSection(&g_flagCs);
}

bool esp_e15_is_target_alive(uintptr_t ptr)
{
    if (!ptr) return false;
    E15Trk* t = trk_find((uint32_t)ptr, false);
    return t && t->state == E15_ST_ALIVE;
}

void esp_e15_force_calib_log(void)
{
    e15_log("[E15][CAL] nodes=%d drawn=%d phase=%d ver=%s whMode=%d proven=%d stop=%d "
            "seh=%ld stats box=%d fill=%d name=%d hp=%d enemy=%d team=%d unk=%d behind=%d",
            g_e15_nodes, g_e15_drawn, g_phase, g_ver_ok ? "OK" : "RO",
            cfg.whMode, g_flagProven ? 1 : 0, g_flagStop ? 1 : 0, (long)g_seh_total,
            g_e15_stat_box, g_e15_stat_fill, g_e15_stat_name, g_e15_stat_hp,
            g_e15_stat_enemy, g_e15_stat_team, g_e15_stat_unk, g_e15_stat_behind);
    int lim = g_entN < 8 ? g_entN : 8;
    for (int i = 0; i < lim; i++) {
        E15EntRec& e = g_ent[i];
        E15Trk* t = trk_find(e.ptr, false);
        e15_log("[E15][CAL] e%d ptr=0x%08X name=%s model=0x%08X kind=%d state=%d "
                "rect=%d gate=%d base=%.1f dist=%.0f vis=%d flags=0x%X",
                i, (unsigned)e.ptr, e.nameOk ? e.name : "?", (unsigned)e.model,
                e.kind, t ? t->state : -1, (t && t->hasRect) ? 1 : 0,
                t ? t->lastGateMask : 0,
                expected_world_h(e.model), e.dist, t ? t->vis : 0, (unsigned)e.flags);
    }
    for (int i = 0; i < E15_MAX_TRK; i++) {
        if (!g_trk[i].used) continue;
        E15Trk& t = g_trk[i];
        if (!t.hasRect) continue;
        e15_log("[E15][CAL] t ptr=0x%08X state=%d h=%.1f rect=(%.0f,%.0f,%.0f,%.0f) "
                "S1=%d S2=%d S3=%d S4=%d forced=%d",
                (unsigned)t.ptr, t.state, t.lastH, t.lastGood[0], t.lastGood[1],
                t.lastGood[2], t.lastGood[3], t.lastS1 ? 1 : 0, t.lastS2 ? 1 : 0,
                t.lastS3 ? 1 : 0, t.lastS4 ? 1 : 0, t.forced);
    }
}

