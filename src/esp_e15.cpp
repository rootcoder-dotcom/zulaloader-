/* ============================================================
   esp_e15.cpp - Zula ESP (acknex.dll 8.4.6.1, SizeOfImage 00A4C000)
   Sabit ofsetler:
     ENGINE_VARS  = base + 0x251770
     FirstEntity  = base + 0x273E80 (slot)
     matView      = *(EV + 0xA04)
     matProj      = *(EV + 0xA0C)
     CameraPos    = base + 0x27FC6C (float X, Y_up, Z_horiz)
   Entity: +0x0C model ptr, +0x10/+0x14/+0x18 int/1024 = (X, Z, Y_up)
   Projeksiyon icin konum (X, Y_up, Z_horiz) olarak cevrilir.
   Matrisler satir-vektor duzeninde: clip = v * V * P.
   ============================================================ */
#include <Windows.h>
#include <d3d9.h>
#include <psapi.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <algorithm>
#include "imgui.h"
#include "ui_theme.h"

#define E1_OFS_MODEL 0x0C        /* eski model pointer (yedek) */
#define E1_OFS_MODEL_NEW 0x260   /* H1: model pointer */
#define E1_OFS_NAME  0x08        /* H1: entity name char* */
#define E1_OFS_POS   0x10
#define E1_OFS_FLAGS 0x34
#define E1_MODEL_FILENAME 0x10   /* H1/H3: model+0x10 dosya adi */
#define E1_EV_OFF 0x251770
#define E1_FIRST_ENTITY_OFF 0x273E80
#define E1_HEAP_MIN_OFF 0x273E84
#define E1_HEAP_MAX_OFF 0x273E88
#define E1_EV_MATVIEW 0xA04
#define E1_EV_MATPROJ 0xA0C
#define E1_EV_MATVIEWPROJ 0xA14
#define E1_EV_CAMERA 0x918
#define E1_EV_ME 0x928
#define E1_EV_PLAYER 0x9B4
#define E1_EV_PD3DDEV 0xA9C
#define E1_FLAG_WH   0x4000u
#define ESP_MAX      2048
#define ESP_WALK     2048
#define PLAYER_HEIGHT 60.f
/* Yerel oyuncu: kameraya ~23 birim mesafedeki PLAYER_BBOX.MDL.
   Yakin takim arkadaslarini elemek icin kamera mesafesi KULLANILMAZ;
   self yalnizca bu yerel konuma cok yakin CHAR_* dugumleri icin isaretlenir. */
#define LOCAL_BBOX_RANGE 60.f
#define SELF_LOCAL_RADIUS 60.f

/* cheat.cpp: gercek D3D9 viewport olculeri */
extern void esp_e15_get_viewport(float* vx, float* vy, float* vw, float* vh);

/* ================= guvenli okuma / yazma ================= */
static volatile LONG g_e15_reads = 0;

static bool lread(uintptr_t addr, void* out, size_t n)
{
    if (!addr || !out || !n) return false;
    InterlockedIncrement(&g_e15_reads);
    __try {
        memcpy(out, (const void*)addr, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static uint32_t lread32(uintptr_t addr, bool* ok)
{
    uint32_t v = 0;
    bool r = lread(addr, &v, 4);
    if (ok) *ok = r;
    return r ? v : 0;
}

static bool lwrite(uintptr_t addr, const void* data, size_t n)
{
    if (!addr || !data || !n) return false;
    DWORD oldProt = 0;
    if (!VirtualProtect((LPVOID)addr, n, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    __try {
        memcpy((void*)addr, data, n);
        DWORD tmp = 0;
        VirtualProtect((LPVOID)addr, n, oldProt, &tmp);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        DWORD tmp = 0;
        VirtualProtect((LPVOID)addr, n, oldProt, &tmp);
        return false;
    }
}

static void e15_log(const char* fmt, ...)
{
    char b[2048];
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

static bool y_log_due(void)
{
    static ULONGLONG last = 0;
    ULONGLONG now = GetTickCount64();
    if (last && (now - last) < 200) return false;
    last = now;
    return true;
}

/* ================= matris dogrulayicilari ================= */
static bool e15_valid_view(const float m[16])
{
    for (int i = 0; i < 16; i++) if (!isfinite(m[i])) return false;
    /* 3x3 satirlar birim (+/-5%) ve dik (<0.1) */
    for (int i = 0; i < 3; i++) {
        float len = sqrtf(m[i*4+0]*m[i*4+0] + m[i*4+1]*m[i*4+1] + m[i*4+2]*m[i*4+2]);
        if (len < 0.95f || len > 1.05f) return false;
    }
    float d01 = m[0]*m[4] + m[1]*m[5] + m[2]*m[6];
    float d02 = m[0]*m[8] + m[1]*m[9] + m[2]*m[10];
    float d12 = m[4]*m[8] + m[5]*m[9] + m[6]*m[10];
    if (fabsf(d01) > 0.1f || fabsf(d02) > 0.1f || fabsf(d12) > 0.1f) return false;
    if (fabsf(m[12]) > 1e5f || fabsf(m[13]) > 1e5f || fabsf(m[14]) > 1e5f) return false;
    return true;
}

static bool e15_valid_proj(const float m[16])
{
    for (int i = 0; i < 16; i++) if (!isfinite(m[i])) return false;
    if (fabsf(m[15]) > 0.05f) return false;
    if (fabsf(m[11]) < 1e-6f && fabsf(m[14]) < 1e-6f) return false;
    if (m[0] < 0.3f || m[0] > 12.0f) return false;
    if (m[5] < 0.3f || m[5] > 12.0f) return false;
    return true;
}

/* ================= R2b: sabit adresleri dogrula ve kilitle ================= */
static uint64_t g_acknex_base = 0;
static uint64_t g_mod_size = 0;
static uint64_t g_r2b_ev = 0;
static uint64_t g_r2b_view = 0;
static uint64_t g_r2b_proj = 0;
static uint64_t g_r2b_mvp = 0;
static uint64_t g_r2b_anchor = 0;
static uint64_t g_r2b_head = 0;       /* FirstEntity SLOT adresi (base+0x273E80) */
static int      g_r2b_gate = 0;       /* 0=FAIL, 1=OK */

static uint64_t e15_ev_addr(void)
{
    if (g_r2b_ev) return g_r2b_ev;
    if (g_acknex_base) return g_acknex_base + E1_EV_OFF;
    return 0;
}

static void r2b_discovery(void)
{
    if (g_r2b_gate == 1) return;

    HMODULE hm = GetModuleHandleA("acknex.dll");
    if (!hm) {
        static ULONGLONG lastFailLog = 0;
        ULONGLONG now = GetTickCount64();
        if (!lastFailLog || (now - lastFailLog) > 2000) {
            lastFailLog = now;
            e15_log("[R2b] gate=FAIL (acknex.dll yok)");
        }
        return;
    }

    uint64_t base = (uint64_t)(uintptr_t)hm;
    g_acknex_base = base;
    {
        MODULEINFO mi{};
        if (K32GetModuleInformation(GetCurrentProcess(), hm, &mi, sizeof(mi)))
            g_mod_size = (uint64_t)mi.SizeOfImage;
    }

    uint64_t evAddr = base + E1_EV_OFF;
    uint64_t headSlot = base + E1_FIRST_ENTITY_OFF;
    uint64_t anchorSlot = base + 0x27FFB8;

    bool okViewPtr = false, okProjPtr = false, okHead = false;
    uint32_t viewPtr = lread32((uintptr_t)(evAddr + 0xA04), &okViewPtr);
    uint32_t projPtr = lread32((uintptr_t)(evAddr + 0xA0C), &okProjPtr);
    uint32_t headNode = lread32((uintptr_t)headSlot, &okHead);

    float V[16], P[16];
    bool viewOk = okViewPtr && viewPtr >= 0x10000 &&
                  lread((uintptr_t)viewPtr, V, sizeof(V)) && e15_valid_view(V);
    bool projOk = okProjPtr && projPtr >= 0x10000 &&
                  lread((uintptr_t)projPtr, P, sizeof(P)) && e15_valid_proj(P);

    bool headOk = okHead && headNode >= 0x10000;
    if (headOk) {
        uint32_t hdr = 0;
        headOk = lread((uintptr_t)headNode, &hdr, 4) && hdr != 0;
    }

    if (viewOk && projOk && headOk) {
        g_r2b_ev = evAddr;
        g_r2b_view = viewPtr;
        g_r2b_proj = projPtr;
        g_r2b_anchor = anchorSlot;
        g_r2b_head = headSlot;
        g_r2b_gate = 1;
        e15_log("[R2b] ev=0x%llX view=0x%llX proj=0x%llX anchor=0x%llX head=0x%llX first=0x%X gate=OK (sabit ofset)",
                (unsigned long long)g_r2b_ev, (unsigned long long)g_r2b_view,
                (unsigned long long)g_r2b_proj, (unsigned long long)g_r2b_anchor,
                (unsigned long long)g_r2b_head, headNode);
    } else {
        static ULONGLONG lastFailLog = 0;
        ULONGLONG now = GetTickCount64();
        if (!lastFailLog || (now - lastFailLog) > 2000) {
            lastFailLog = now;
            e15_log("[R2b] gate=PENDING viewOk=%d projOk=%d headOk=%d (ev=0x%llX v=0x%X p=0x%X)",
                    viewOk ? 1 : 0, projOk ? 1 : 0, headOk ? 1 : 0,
                    (unsigned long long)evAddr, viewPtr, projPtr);
        }
    }
}

/* ================= model ismi / oyuncu tanima ================= */
static bool e15_model_name(uint32_t model, char* out, size_t n)
{
    if (!out || n < 2) return false;
    out[0] = 0;
    if (model < 0x10000) return false;

    char buf[64];
    memset(buf, 0, sizeof(buf));
    if (!lread((uintptr_t)model, buf, 48)) {
        if (!lread((uintptr_t)model, buf, 24)) return false;
    }
    buf[sizeof(buf) - 1] = '\0';

    size_t i = 0;
    for (; i + 1 < n && buf[i]; i++) {
        unsigned char c = (unsigned char)buf[i];
        out[i] = (c >= 32 && c < 127) ? (char)c : '?';
    }
    out[i] = '\0';
    return i > 0;
}

static bool e15_addr_readable(uint32_t addr)
{
    if (addr < 0x10000) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery((LPCVOID)(uintptr_t)addr, &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    return true;
}

/* H3: model+0x10 inline karakter dizisi (yedek: pointer). En fazla 32 karakter. */
static bool e15_finite_name(const char* buf, size_t maxLen, char* out, size_t n)
{
    if (!out || n < 2) return false;
    out[0] = 0;
    size_t len = 0;
    while (len < maxLen && buf[len]) {
        unsigned char c = (unsigned char)buf[len];
        if (c < 32 || c > 126) return false;
        len++;
    }
    if (len == 0) return false;
    if (len > 32) len = 32;
    size_t cp = len;
    if (cp + 1 > n) cp = n - 1;
    memcpy(out, buf, cp);
    out[cp] = 0;
    return cp > 0;
}

static bool e15_model_file_name(uint32_t model, char* out, size_t n)
{
    if (!out || n < 2) return false;
    out[0] = 0;
    if (model < 0x10000) return false;

    char buf[33];
    memset(buf, 0, sizeof(buf));
    if (lread((uintptr_t)(model + E1_MODEL_FILENAME), buf, 32)) {
        buf[32] = 0;
        if (e15_finite_name(buf, 32, out, n)) return true;
    }
    /* yedek: model+0x10 bir char* pointer ise */
    bool okPtr = false;
    uint32_t sp = lread32((uintptr_t)(model + E1_MODEL_FILENAME), &okPtr);
    if (okPtr && sp >= 0x10000 && lread((uintptr_t)sp, buf, 32)) {
        buf[32] = 0;
        if (e15_finite_name(buf, 32, out, n)) return true;
    }
    out[0] = 0;
    return false;
}

/* ================= H1: yeni ofset dogrulama ================= */
struct H1State {
    uint32_t first;
    bool first_ok;
    bool heap_icinde;
    uint32_t heap_min;
    uint32_t heap_max;
    uint32_t model;
    bool model_ok;
    bool isim_ok;
};
static H1State g_h1{};
static uint32_t g_heap_min = 0, g_heap_max = 0;
static bool g_heap_ok = false;

static void h1_probe(void)
{
    memset(&g_h1, 0, sizeof(g_h1));
    uint64_t base = g_acknex_base ? g_acknex_base
                                  : (uint64_t)(uintptr_t)GetModuleHandleA("acknex.dll");
    if (!base) return;

    bool okMin = false, okMax = false, okFirst = false;
    g_h1.heap_min = lread32((uintptr_t)(base + E1_HEAP_MIN_OFF), &okMin);
    g_h1.heap_max = lread32((uintptr_t)(base + E1_HEAP_MAX_OFF), &okMax);
    g_heap_min = g_h1.heap_min;
    g_heap_max = g_h1.heap_max;
    g_heap_ok = okMin && okMax && g_heap_min >= 0x10000 && g_heap_max > g_heap_min;

    g_h1.first = lread32((uintptr_t)(base + E1_FIRST_ENTITY_OFF), &okFirst);
    g_h1.first_ok = okFirst && g_h1.first >= 0x10000;
    g_h1.heap_icinde = g_h1.first_ok && g_heap_ok &&
                       g_h1.first >= g_heap_min && g_h1.first < g_heap_max;

    if (!g_h1.first_ok) return;

    bool okModel = false;
    uint32_t model = lread32((uintptr_t)((uint64_t)g_h1.first + E1_OFS_MODEL_NEW), &okModel);
    if (!okModel || model < 0x10000) {
        model = lread32((uintptr_t)((uint64_t)g_h1.first + E1_OFS_MODEL), &okModel);
    }
    g_h1.model = okModel ? model : 0;
    if (okModel && model >= 0x10000) {
        char mn[36];
        g_h1.model_ok = e15_addr_readable(model) &&
                        e15_model_file_name(model, mn, sizeof(mn));
    }

    bool okName = false;
    uint32_t namePtr = lread32((uintptr_t)((uint64_t)g_h1.first + E1_OFS_NAME), &okName);
    if (okName) {
        if (namePtr == 0) g_h1.isim_ok = true;
        else {
            char tmp[2] = { 0, 0 };
            g_h1.isim_ok = lread((uintptr_t)namePtr, tmp, 1);
        }
    }
}

/* H5: 12 bagimsiz ozellik anahtari ui_cfg.ini'de kalici mi? */
static bool h5_config_ok(void)
{
    static const char* keys[12] = {
        "box", "fill", "chamfer", "snapline", "nm", "dist",
        "hpBar", "weaponName", "filtTeam", "teamColor",
        "visFade", "offscreenArrow"
    };
    FILE* f = fopen("C:\\zula\\ui_cfg.ini", "r");
    if (!f) return false;
    bool seen[12] = { false, false, false, false, false, false,
                      false, false, false, false, false, false };
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        for (int i = 0; i < 12; i++) {
            size_t n = strlen(keys[i]);
            if (strncmp(line, keys[i], n) == 0 && line[n] == '=') seen[i] = true;
        }
    }
    fclose(f);
    for (int i = 0; i < 12; i++) if (!seen[i]) return false;
    return true;
}

static bool e15_is_char_player(const char* s)
{
    if (!s || strncmp(s, "CHAR_", 5) != 0) return false;
    if (!strstr(s, "MESH")) return false;
    if (strstr(s, "ANIM")) return false;
    if (!strstr(s, ".MDL")) return false;
    return true;
}

/* ================= kamera konumu ================= */
static bool e15_camera_pos(float cam[3])
{
    if (!g_acknex_base) return false;
    if (lread((uintptr_t)(g_acknex_base + 0x27FC6C), cam, 12)) {
        if (isfinite(cam[0]) && isfinite(cam[1]) && isfinite(cam[2])) return true;
    }
    /* yedek: matViewInv satir 3 (EV+0xA08) */
    if (g_r2b_ev) {
        bool ok = false;
        uint32_t mvi = lread32((uintptr_t)(g_r2b_ev + 0xA08), &ok);
        float m[16];
        if (ok && mvi >= 0x10000 && lread((uintptr_t)mvi, m, sizeof(m))) {
            cam[0] = m[12]; cam[1] = m[13]; cam[2] = m[14];
            if (isfinite(cam[0]) && isfinite(cam[1]) && isfinite(cam[2])) return true;
        }
    }
    return false;
}

/* ================= entity listesi ================= */
static struct Ent {
    uint64_t ptr;
    float p[3];       /* projeksiyon uzayi: (X, Y_up, Z_horiz) */
    float camDist;
    uint32_t flags;
    uint32_t model;
    char name[48];
    bool isChar;
    bool isBbox;
    bool zeroPos;
    bool self;
    bool hasCamDist;
    bool modelNameOk;   /* H3: model+0x10 gecerli isim */
    bool isPlayerModel; /* H3: model adi oyuncu kumesinde */
    bool hasTeam;       /* H4: takim alani okundu */
    bool sameTeam;      /* H4: kendi takiminda */
    int32_t teamVal;
} g_e[ESP_MAX];
static int g_nE = 0;
static int g_char_n = 0, g_bbox_n = 0, g_zero_n = 0, g_self_n = 0;
static int g_h6_heap_disi = 0;
static bool g_cam_ok = false;
static float g_cam_pos[3] = { 0.f, 0.f, 0.f };
static bool g_local_ok = false;
static float g_local_pos[3] = { 0.f, 0.f, 0.f };

/* +0x10/+0x14/+0x18 int/1024 = (X, Z_horiz, Y_up)
   matris projeksiyonu icin (X, Y_up, Z_horiz) olarak dondurur. */
static bool e15_pos(uintptr_t ep, float p[3], bool* rawZero)
{
    int32_t iv[3] = { 0, 0, 0 };
    if (!lread(ep + E1_OFS_POS, iv, sizeof(iv))) return false;
    if (rawZero) *rawZero = (iv[0] == 0 && iv[1] == 0 && iv[2] == 0);

    long long ax = iv[0] < 0 ? -(long long)iv[0] : (long long)iv[0];
    long long ay = iv[1] < 0 ? -(long long)iv[1] : (long long)iv[1];
    long long az = iv[2] < 0 ? -(long long)iv[2] : (long long)iv[2];
    if (ax >= 0x40000000LL || ay >= 0x40000000LL || az >= 0x40000000LL) return false;

    float a = (float)iv[0] / 1024.f;  /* X */
    float b = (float)iv[1] / 1024.f;  /* Z_horiz */
    float c = (float)iv[2] / 1024.f;  /* Y_up */
    if (!isfinite(a) || !isfinite(b) || !isfinite(c)) return false;

    p[0] = a;
    p[1] = c;
    p[2] = b;
    return true;
}

static void collect_entities(void)
{
    g_nE = 0;
    g_char_n = g_bbox_n = g_zero_n = g_self_n = 0;
    g_h6_heap_disi = 0;
    g_local_ok = false;
    g_cam_ok = e15_camera_pos(g_cam_pos);
    if (!g_r2b_head || !g_acknex_base) return;

    uint32_t first = 0;
    if (!lread(g_r2b_head, &first, 4) || first < 0x10000) return;

    const bool heapOk = g_heap_ok && g_heap_min >= 0x10000 && g_heap_max > g_heap_min;

    __try {
        uint64_t firstAddr = (uint64_t)first;
        uint64_t cur = firstAddr;
        int visited = 0;
        while (cur && visited < ESP_WALK) {
            if (visited > 0 && cur == firstAddr) break;
            visited++;

            /* H6: heap sinirlari disindaki dugumleri at */
            if (heapOk && (cur < (uint64_t)g_heap_min || cur >= (uint64_t)g_heap_max)) {
                g_h6_heap_disi++;
                bool okNext = false;
                uint32_t nx = lread32((uintptr_t)(cur + 0x04), &okNext);
                cur = okNext ? nx : 0;
                continue;
            }

            bool okModel = false;
            uint32_t modelNew = lread32((uintptr_t)(cur + E1_OFS_MODEL_NEW), &okModel);
            bool okModelOld = false;
            uint32_t modelOld = lread32((uintptr_t)(cur + E1_OFS_MODEL), &okModelOld);
            if (!okModel) modelNew = 0;
            if (!okModelOld) modelOld = 0;
            if (modelNew == 0 && modelOld == 0) {
                bool okNext = false;
                uint32_t nx = lread32((uintptr_t)(cur + 0x04), &okNext);
                cur = okNext ? nx : 0;
                continue;
            }

            float p[3] = { 0.f, 0.f, 0.f };
            bool zeroPos = false;
            bool posOk = e15_pos((uintptr_t)cur, p, &zeroPos);

            bool okFlags = false;
            uint32_t flags = lread32((uintptr_t)(cur + E1_OFS_FLAGS), &okFlags);

            char name[48] = { 0 };
            bool nameOk = false;
            uint32_t model = 0;
            if (modelNew >= 0x10000 && e15_model_file_name(modelNew, name, sizeof(name))) {
                nameOk = true;
                model = modelNew;
            } else if (modelOld >= 0x10000 && e15_model_name(modelOld, name, sizeof(name))) {
                nameOk = true;
                model = modelOld;
            }
            if (!model) model = modelNew ? modelNew : modelOld;

            bool isChar = e15_is_char_player(name);
            bool isBbox = (strcmp(name, "PLAYER_BBOX.MDL") == 0);
            if (isChar) g_char_n++;
            if (isBbox) g_bbox_n++;
            if (zeroPos) g_zero_n++;

            float camDist = 0.f;
            bool hasCamDist = false;
            if (posOk && g_cam_ok) {
                float dx = p[0] - g_cam_pos[0];
                float dy = p[1] - g_cam_pos[1];
                float dz = p[2] - g_cam_pos[2];
                float d = sqrtf(dx * dx + dy * dy + dz * dz);
                if (isfinite(d)) { camDist = d; hasCamDist = true; }
            }

            if (posOk && g_nE < ESP_MAX) {
                Ent& e = g_e[g_nE];
                e.ptr = cur;
                e.p[0] = p[0]; e.p[1] = p[1]; e.p[2] = p[2];
                e.camDist = camDist;
                e.flags = okFlags ? flags : 0u;
                e.model = model;
                memcpy(e.name, name, sizeof(e.name));
                e.name[sizeof(e.name) - 1] = '\0';
                e.isChar = isChar;
                e.isBbox = isBbox;
                e.zeroPos = zeroPos;
                e.self = false;
                e.hasCamDist = hasCamDist;
                e.modelNameOk = nameOk;
                e.isPlayerModel = false;
                e.hasTeam = false;
                e.sameTeam = false;
                e.teamVal = 0;
                g_nE++;
            }

            bool okNext = false;
            uint32_t nx = lread32((uintptr_t)(cur + 0x04), &okNext);
            cur = okNext ? nx : 0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_nE = 0;
    }

    /* Yerel oyuncu: kameraya en yakin PLAYER_BBOX.MDL (camDist ~23).
       Konumu yerel oyuncu referansi olarak saklanir. */
    int localBbox = -1;
    float localD = 1.e30f;
    for (int i = 0; i < g_nE; i++) {
        if (!g_e[i].isBbox || g_e[i].zeroPos || !g_e[i].hasCamDist) continue;
        if (g_e[i].camDist < localD) { localD = g_e[i].camDist; localBbox = i; }
    }
    if (localBbox >= 0 && localD < LOCAL_BBOX_RANGE) {
        g_local_ok = true;
        g_local_pos[0] = g_e[localBbox].p[0];
        g_local_pos[1] = g_e[localBbox].p[1];
        g_local_pos[2] = g_e[localBbox].p[2];
    }

    /* Self: yalnizca yerel oyuncu konumuna cok yakin CHAR_* dugumleri.
       Takim arkadaslari kamera yakinligina gore elenmez. */
    if (g_local_ok) {
        for (int i = 0; i < g_nE; i++) {
            if (!g_e[i].isChar || g_e[i].zeroPos) continue;
            float dx = g_e[i].p[0] - g_local_pos[0];
            float dy = g_e[i].p[1] - g_local_pos[1];
            float dz = g_e[i].p[2] - g_local_pos[2];
            float d = sqrtf(dx * dx + dy * dy + dz * dz);
            if (isfinite(d) && d < SELF_LOCAL_RADIUS) g_e[i].self = true;
        }
    }
    for (int i = 0; i < g_nE; i++) {
        if (g_e[i].self) g_self_n++;
    }
}

/* ================= H3: model adi kumeleme =================
   Her dugum model(+0x260) -> model+0x10 dosya adi (en fazla 32 karakter).
   Adlar (ad, adet, ortalama mesafe) olarak kumelenir; adet 2..40 ve
   ortalama mesafe < 6000 olan adlar oyuncu modeli sayilir. */
#define H3_MAX 512
struct H3Cluster {
    char name[36];
    int count;
    double sumDist;
    int distN;
    float avg;
    bool selected;
};
static H3Cluster g_h3c[H3_MAX];
static int g_h3n = 0;
static int g_h3_gecen = 0, g_h3_dugum = 0, g_h3_secN = 0;
static char g_h3_line[1900];

static void h3_cluster_and_filter(void)
{
    g_h3n = 0;
    g_h3_gecen = 0;
    g_h3_dugum = g_nE;
    g_h3_secN = 0;
    g_h3_line[0] = 0;

    for (int i = 0; i < g_nE; i++) {
        Ent& e = g_e[i];
        e.isPlayerModel = false;
        if (!e.modelNameOk || !e.name[0]) continue;
        int c = -1;
        for (int k = 0; k < g_h3n; k++) {
            if (strncmp(g_h3c[k].name, e.name, 32) == 0) { c = k; break; }
        }
        if (c < 0) {
            if (g_h3n >= H3_MAX) continue;
            c = g_h3n++;
            memset(&g_h3c[c], 0, sizeof(g_h3c[c]));
            strncpy(g_h3c[c].name, e.name, 32);
            g_h3c[c].name[32] = 0;
        }
        g_h3c[c].count++;
        if (e.hasCamDist && isfinite(e.camDist)) {
            g_h3c[c].sumDist += (double)e.camDist;
            g_h3c[c].distN++;
        }
    }

    for (int k = 0; k < g_h3n; k++) {
        H3Cluster& c = g_h3c[k];
        c.avg = (c.distN > 0) ? (float)(c.sumDist / (double)c.distN) : 1.e9f;
        c.selected = (c.count >= 2 && c.count <= 40 && c.avg < 6000.f);
        if (c.selected) g_h3_secN++;
    }

    for (int i = 0; i < g_nE; i++) {
        Ent& e = g_e[i];
        if (!e.modelNameOk || !e.name[0]) continue;
        for (int k = 0; k < g_h3n; k++) {
            if (g_h3c[k].selected && strncmp(g_h3c[k].name, e.name, 32) == 0) {
                e.isPlayerModel = true;
                g_h3_gecen++;
                break;
            }
        }
    }

    int off = 0;
    char* line = g_h3_line;
    size_t cap = sizeof(g_h3_line);
    off += snprintf(line + off, cap - (size_t)off, "H3 adlar=(");
    int shown = 0;
    for (int pass = 0; pass < 2 && shown < 20; pass++) {
        for (int k = 0; k < g_h3n && shown < 20; k++) {
            if (g_h3c[k].count < 2) continue;
            if (pass == 0 && !g_h3c[k].selected) continue;
            if (pass == 1 && g_h3c[k].selected) continue;
            if (off >= (int)cap - 64) break;
            off += snprintf(line + off, cap - (size_t)off, "%s%s:%d:%.0f",
                            shown ? "," : "", g_h3c[k].name,
                            g_h3c[k].count, g_h3c[k].avg);
            shown++;
        }
    }
    off += snprintf(line + off, cap - (size_t)off, ") secilen=(");
    int shownSel = 0;
    for (int k = 0; k < g_h3n && shownSel < 12; k++) {
        if (!g_h3c[k].selected) continue;
        if (off >= (int)cap - 64) break;
        off += snprintf(line + off, cap - (size_t)off, "%s%s:%d:%.0f",
                        shownSel ? "," : "", g_h3c[k].name,
                        g_h3c[k].count, g_h3c[k].avg);
        shownSel++;
    }
    snprintf(line + off, cap - (size_t)off, ") gecen=%d dugum=%d",
             g_h3_gecen, g_h3_dugum);
}

/* ================= aday secimi =================
   Yalniz CHAR_*MESH*.MDL (oyuncu govde/karakter meshleri), sifir konum ve
   yerel oyuncu haric. Eski flags&0x200 kurali kaldirildi. */
static bool g_aday[ESP_MAX];
static int  g_aday_n = 0;
static int  g_z_kural = 0;

/* ================= G1: kendi govdesi dislama =================
   Kamera (EV+0x918) ve player (EV+0x9B4) pointer degerleri her karede
   okunur. Dugum == camera, dugum == player veya konum kameraya 45
   birimden yakin ise aday listesine girmez. */
#define G1_CAM_DIST 45.f
static uint32_t g_g1_cam_ptr = 0, g_g1_plr_ptr = 0, g_g1_me_ptr = 0;
static int g_g1_dusen_mesafe = 0, g_g1_dusen_ptr = 0;
static int g_h6_kendi = 0, g_h6_ceset = 0;

static bool g1_drop_entity(const Ent& e, uint32_t camPtr, uint32_t plrPtr, uint32_t mePtr)
{
    if (camPtr && e.ptr == (uint64_t)camPtr) return true;
    if (plrPtr && e.ptr == (uint64_t)plrPtr) return true;
    if (mePtr && e.ptr == (uint64_t)mePtr) return true;
    if (g_cam_ok && e.hasCamDist && isfinite(e.camDist) && e.camDist < G1_CAM_DIST) return true;
    return false;
}

/* ================= G3: ceset / gecersizlik temizligi =================
   Her karede flags (+0x34) ve model (+0x0C) yeniden okunur; pozisyon
   sentinel veya son 10 karede hic degismemis ve actor biti (0x200)
   yoksa gecersiz sayilir. Gecersizlik 3 ardisik karede kesinlesir;
   tek kare titremesinde aday listede kalir. */
#define G3_INVALID_LIMIT 3
#define G3_STATIC_FRAMES 10
#define G3_ACTOR_BIT 0x200u
#define G3_POS_EPS 0.05f

struct G3Track {
    uint64_t ptr;
    bool used;
    bool dropped;
    bool cached;
    int  sameFrames;
    int  invalidFrames;
    int  absentFrames;
    float lastP[3];
    Ent  cache;
};
static G3Track g_g3[ESP_MAX];
static int g_g3N = 0;
static bool g_g3_valid[ESP_MAX];
static int g_g3_actor_yok = 0, g_g3_model_yok = 0, g_g3_statik = 0, g_g3_dusen = 0;
static ULONGLONG g_g3_last_log = 0;

static void g3_validate(void)
{
    g_h6_ceset = 0;
    for (int i = 0; i < ESP_MAX; i++) g_g3_valid[i] = false;

    /* Mevcut g_e dugumleri icin eslesen takip kayitlarini isaretle. */
    for (int i = 0; i < g_nE; i++) {
        if (!g_e[i].isChar) { g_g3_valid[i] = false; continue; }
        uint64_t ptr = g_e[i].ptr;
        int ti = -1;
        for (int k = 0; k < g_g3N; k++) {
            if (g_g3[k].used && g_g3[k].ptr == ptr) { ti = k; break; }
        }
        if (ti < 0) {
            if (g_g3N >= ESP_MAX) { g_g3_valid[i] = false; continue; }
            ti = g_g3N++;
            G3Track& t0 = g_g3[ti];
            memset(&t0, 0, sizeof(t0));
            t0.ptr = ptr;
            t0.used = true;
            t0.cached = false;
            t0.cache = g_e[i];
            t0.lastP[0] = g_e[i].p[0];
            t0.lastP[1] = g_e[i].p[1];
            t0.lastP[2] = g_e[i].p[2];
        }
        G3Track& t = g_g3[ti];
        t.absentFrames = 0;

        bool okF = false, okM = false, okP = false;
        uint32_t flags = lread32((uintptr_t)ptr + E1_OFS_FLAGS, &okF);
        uint32_t model = lread32((uintptr_t)ptr + E1_OFS_MODEL_NEW, &okM);
        if (!okM || model == 0) model = lread32((uintptr_t)ptr + E1_OFS_MODEL, &okM);
        int32_t iv[3] = { 0, 0, 0 };
        okP = lread((uintptr_t)ptr + E1_OFS_POS, iv, sizeof(iv));

        bool sentinel = !okP;
        if (okP) {
            for (int a = 0; a < 3; a++) {
                if (iv[a] == (int32_t)0x80000000) sentinel = true;
                long long av = iv[a] < 0 ? -(long long)iv[a] : (long long)iv[a];
                if (av >= 0x40000000LL) sentinel = true;
            }
        }
        bool posOk = okP && !sentinel;
        float p[3] = { t.lastP[0], t.lastP[1], t.lastP[2] };
        if (posOk) {
            float a = (float)iv[0] / 1024.f;
            float b = (float)iv[1] / 1024.f;
            float c = (float)iv[2] / 1024.f;
            p[0] = a; p[1] = c; p[2] = b;   /* (X, Y_up, Z_horiz) */
            if (!isfinite(p[0]) || !isfinite(p[1]) || !isfinite(p[2])) posOk = false;
        }
        bool actor = okF && ((flags & G3_ACTOR_BIT) != 0);
        bool modelOk = okM && model != 0;

        if (posOk) {
            float dx = p[0] - t.lastP[0], dy = p[1] - t.lastP[1], dz = p[2] - t.lastP[2];
            if (sqrtf(dx * dx + dy * dy + dz * dz) > G3_POS_EPS) {
                t.lastP[0] = p[0]; t.lastP[1] = p[1]; t.lastP[2] = p[2];
                t.sameFrames = 0;
            } else {
                t.sameFrames++;
            }
        }

        bool valid = true;
        int reason = 0;   /* 1 actor, 2 model, 3 statik */
        if (!actor) { valid = false; reason = 1; g_g3_actor_yok++; g_h6_ceset++; }
        else if (!modelOk) { valid = false; reason = 2; g_g3_model_yok++; }
        else if (!posOk) { valid = false; reason = 3; g_g3_statik++; }
        else if (t.sameFrames >= G3_STATIC_FRAMES && !actor) { valid = false; reason = 3; g_g3_statik++; }

        if (valid) {
            t.invalidFrames = 0;
            t.dropped = false;
            t.cached = true;
            t.cache = g_e[i];
            t.cache.p[0] = p[0]; t.cache.p[1] = p[1]; t.cache.p[2] = p[2];
            t.cache.flags = flags;
            t.cache.model = model;
            t.cache.zeroPos = false;
        } else {
            t.invalidFrames++;
            /* Tek karelik gecersizlikte son gecerli konum korunur. */
            if (t.cached) {
                g_e[i].p[0] = t.lastP[0];
                g_e[i].p[1] = t.lastP[1];
                g_e[i].p[2] = t.lastP[2];
            }
            if (t.invalidFrames >= G3_INVALID_LIMIT && !t.dropped) {
                t.dropped = true;
                g_g3_dusen++;
            }
        }
        g_g3_valid[i] = (t.invalidFrames < G3_INVALID_LIMIT);
        (void)reason;
    }

    /* Listeden bu karede dusen ama 3 kare dolmamis (tek kare titreme)
       adaylari son gecerli konumlariyla koru. */
    for (int k = 0; k < g_g3N; k++) {
        G3Track& t = g_g3[k];
        if (!t.used) continue;
        bool present = false;
        for (int i = 0; i < g_nE; i++) {
            if (g_e[i].isChar && g_e[i].ptr == t.ptr) { present = true; break; }
        }
        if (present) continue;
        t.absentFrames++;
        t.invalidFrames++;
        g_g3_actor_yok++;
        g_h6_ceset++;
        if (t.invalidFrames >= G3_INVALID_LIMIT && !t.dropped) {
            t.dropped = true;
            g_g3_dusen++;
        }
        if (!t.dropped && t.cached && t.invalidFrames < G3_INVALID_LIMIT && g_nE < ESP_MAX) {
            Ent& ce = g_e[g_nE];
            ce = t.cache;
            ce.ptr = t.ptr;
            ce.p[0] = t.lastP[0]; ce.p[1] = t.lastP[1]; ce.p[2] = t.lastP[2];
            g_g3_valid[g_nE] = true;
            g_nE++;
        }
    }

    /* Eski/kaybolmus kayitlari temizle. */
    int w = 0;
    for (int k = 0; k < g_g3N; k++) {
        G3Track& t = g_g3[k];
        if (!t.used) continue;
        bool present = false;
        for (int i = 0; i < g_nE; i++) {
            if (g_e[i].isChar && g_e[i].ptr == t.ptr) { present = true; break; }
        }
        if (!present && t.dropped && t.absentFrames > 30) continue;
        if (w != k) g_g3[w] = t;
        w++;
    }
    g_g3N = w;

    ULONGLONG now = GetTickCount64();
    if (!g_g3_last_log || (now - g_g3_last_log) >= 1000) {
        g_g3_last_log = now;
        e15_log("G3 actor_yok=%d model_yok=%d statik=%d dusen=%d",
                g_g3_actor_yok, g_g3_model_yok, g_g3_statik, g_g3_dusen);
    }
}

/* ================= H4: otomatik takim tespiti =================
   player (EV+0x9B4) dugumunun int32 alanlari 0x00..0x300 taranir.
   Aday alanda oyuncunun degeri X, diger oyuncular X ve Y (tek farkli
   deger) kumelerine ayrilir; her kumede en az 2 uye olmali. En dengeli
   (sonra en kucuk ofset) aday TEAM_OFS olur. */
static uint32_t g_h4_team_ofs = 0;
static int32_t  g_h4_kendi = 0;
static bool     g_h4_ok = false;
static bool     g_h4_has_ofs = false;
static int      g_h4_ayni = 0, g_h4_farkli = 0;
static uint64_t g_h4_player_ptr = 0;
static ULONGLONG g_h4_scan_t = 0;

static void h4_detect_team(void)
{
    g_h4_ok = false;
    g_h4_ayni = g_h4_farkli = 0;
    for (int i = 0; i < g_nE; i++) {
        g_e[i].hasTeam = false;
        g_e[i].sameTeam = false;
        g_e[i].teamVal = 0;
    }

    uint64_t ev = e15_ev_addr();
    bool okp = false, okm = false;
    uint32_t plrPtr = ev ? lread32((uintptr_t)(ev + E1_EV_PLAYER), &okp) : 0;
    uint32_t mePtr  = ev ? lread32((uintptr_t)(ev + E1_EV_ME), &okm) : 0;
    if (!okp) plrPtr = 0;
    if (!okm) mePtr = 0;

    int pi = -1;
    if (plrPtr >= 0x10000) {
        for (int i = 0; i < g_nE; i++)
            if (g_e[i].ptr == (uint64_t)plrPtr) { pi = i; break; }
    }
    if (pi < 0 && mePtr >= 0x10000) {
        for (int i = 0; i < g_nE; i++)
            if (g_e[i].ptr == (uint64_t)mePtr) { pi = i; break; }
    }
    if (pi < 0) {
        for (int i = 0; i < g_nE; i++) {
            if (g_e[i].isChar && g_e[i].self) { pi = i; break; }
        }
    }
    if (pi < 0) { g_h4_kendi = 0; return; }
    const uint64_t pnode = g_e[pi].ptr;

    int others[ESP_MAX];
    int otherN = 0;
    for (int i = 0; i < g_nE && otherN < ESP_MAX; i++) {
        if (i == pi) continue;
        if (!g_e[i].isChar || !g_e[i].isPlayerModel || g_e[i].zeroPos) continue;
        if (g_e[i].ptr == pnode) continue;
        others[otherN++] = i;
    }

    ULONGLONG now = GetTickCount64();
    const bool playerChanged = (g_h4_player_ptr != pnode);
    bool needScan = playerChanged || !g_h4_scan_t;
    if (!needScan) {
        ULONGLONG age = now - g_h4_scan_t;
        needScan = g_h4_has_ofs ? (age >= 3000) : (age >= 1000);
    }
    if (needScan) {
        g_h4_scan_t = now;
        g_h4_player_ptr = pnode;
        uint32_t bestOfs = 0;
        bool bestFound = false;
        int bestBal = 0;
        if (otherN >= 4) {
            for (uint32_t off = 0; off <= 0x300; off += 4) {
                bool okv = false;
                int32_t pv = (int32_t)lread32((uintptr_t)(pnode + off), &okv);
                if (!okv) continue;
                int same = 0, diff = 0, diffDistinct = 0;
                int32_t seen[8] = { 0 };
                int seenN = 0;
                bool fail = false;
                for (int j = 0; j < otherN; j++) {
                    bool ok2 = false;
                    int32_t v = (int32_t)lread32((uintptr_t)(g_e[others[j]].ptr + off), &ok2);
                    if (!ok2) { fail = true; break; }
                    if (v == pv) {
                        same++;
                    } else {
                        diff++;
                        bool f = false;
                        for (int s = 0; s < seenN; s++) if (seen[s] == v) { f = true; break; }
                        if (!f) {
                            if (seenN < 8) seen[seenN++] = v;
                            diffDistinct++;
                        }
                    }
                }
                if (fail) continue;
                if (same >= 2 && diff >= 2 && diffDistinct == 1) {
                    int bal = same - diff;
                    if (bal < 0) bal = -bal;
                    if (!bestFound || bal < bestBal ||
                        (bal == bestBal && off < bestOfs)) {
                        bestFound = true;
                        bestBal = bal;
                        bestOfs = off;
                    }
                }
            }
        }
        g_h4_has_ofs = bestFound;
        g_h4_team_ofs = bestFound ? bestOfs : 0;
    }

    if (!g_h4_has_ofs) { g_h4_kendi = 0; return; }
    bool okv = false;
    int32_t pv = (int32_t)lread32((uintptr_t)(pnode + g_h4_team_ofs), &okv);
    if (!okv) return;
    g_h4_kendi = pv;
    g_h4_ok = true;
    int same = 0, diff = 0;
    for (int i = 0; i < g_nE; i++) {
        if (!g_e[i].isChar || !g_e[i].isPlayerModel) continue;
        bool ok2 = false;
        int32_t v = (int32_t)lread32((uintptr_t)(g_e[i].ptr + g_h4_team_ofs), &ok2);
        if (!ok2) continue;
        g_e[i].hasTeam = true;
        g_e[i].teamVal = v;
        g_e[i].sameTeam = (v == pv);
        if (i != pi) {
            if (v == pv) same++;
            else diff++;
        }
    }
    g_h4_ayni = same;
    g_h4_farkli = diff;
}

static void z_select_candidates(bool doLog)
{
    for (int i = 0; i < ESP_MAX; i++) g_aday[i] = false;
    g_aday_n = 0;
    int charN = 0, selfN = 0, zeroN = 0;

    /* G1/H6: kamera, me ve player pointer degerleri EV+0x918 / 0x928 / 0x9B4 */
    uint64_t ev = g_r2b_ev ? g_r2b_ev : (g_acknex_base ? g_acknex_base + 0x251770 : 0);
    bool okCam = false, okPlr = false, okMe = false;
    g_g1_cam_ptr = ev ? lread32((uintptr_t)(ev + 0x918), &okCam) : 0;
    g_g1_plr_ptr = ev ? lread32((uintptr_t)(ev + 0x9B4), &okPlr) : 0;
    g_g1_me_ptr  = ev ? lread32((uintptr_t)(ev + 0x928), &okMe) : 0;
    if (!okCam) g_g1_cam_ptr = 0;
    if (!okPlr) g_g1_plr_ptr = 0;
    if (!okMe)  g_g1_me_ptr = 0;

    g_g1_dusen_mesafe = 0;
    g_g1_dusen_ptr = 0;
    for (int i = 0; i < g_nE; i++) {
        const Ent& e = g_e[i];
        if (g_g1_cam_ptr && e.ptr == (uint64_t)g_g1_cam_ptr) g_g1_dusen_ptr++;
        if (g_g1_plr_ptr && e.ptr == (uint64_t)g_g1_plr_ptr) g_g1_dusen_ptr++;
        if (g_g1_me_ptr && e.ptr == (uint64_t)g_g1_me_ptr) g_g1_dusen_ptr++;
        if (g_cam_ok && e.hasCamDist && isfinite(e.camDist) && e.camDist < G1_CAM_DIST)
            g_g1_dusen_mesafe++;
    }

    for (int i = 0; i < g_nE; i++) {
        if (!g_e[i].isChar) continue;
        charN++;
        if (!g_e[i].isPlayerModel) continue;         /* H3: oyuncu modeli */
        if (g_e[i].zeroPos) { zeroN++; continue; }
        if (g_e[i].self) { selfN++; continue; }
        if (!g_g3_valid[i]) continue;                 /* G3 gecersiz/ceset */
        if (g1_drop_entity(g_e[i], g_g1_cam_ptr, g_g1_plr_ptr, g_g1_me_ptr)) continue; /* G1/H6 */
        g_aday[i] = true;
        g_aday_n++;
    }
    g_h6_kendi = 0;
    for (int i = 0; i < g_nE; i++) {
        if (!g_aday[i]) continue;
        const Ent& e = g_e[i];
        const bool own = e.self ||
            (g_g1_cam_ptr && e.ptr == (uint64_t)g_g1_cam_ptr) ||
            (g_g1_me_ptr && e.ptr == (uint64_t)g_g1_me_ptr) ||
            (g_g1_plr_ptr && e.ptr == (uint64_t)g_g1_plr_ptr) ||
            (g_cam_ok && e.hasCamDist && isfinite(e.camDist) && e.camDist < G1_CAM_DIST);
        if (own) g_h6_kendi++;
    }
    g_z_kural = 1; /* model_char */
    if (doLog) {
        e15_log("[Z2] aday=%d char=%d self=%d sifir=%d kural=char_model",
                g_aday_n, charN, selfN, zeroN);
        e15_log("G1 cam=0x%08X me=0x%08X plr=0x%08X dusen_mesafe=%d dusen_ptr=%d",
                (unsigned)g_g1_cam_ptr, (unsigned)g_g1_me_ptr,
                (unsigned)g_g1_plr_ptr, g_g1_dusen_mesafe, g_g1_dusen_ptr);
    }
}

static void z1_log(void)
{
    e15_log("[Z1] dugum=%d char=%d bbox=%d self=%d sifir=%d camOk=%d cam=(%.1f,%.1f,%.1f)",
            g_nE, g_char_n, g_bbox_n, g_self_n, g_zero_n, g_cam_ok ? 1 : 0,
            g_cam_pos[0], g_cam_pos[1], g_cam_pos[2]);
}

static void z5_dump(void)
{
    char buf[480];
    int off = 0;
    int shown = 0;
    buf[0] = '\0';
    for (int i = 0; i < g_nE && shown < 8 && off < 360; i++) {
        if (!g_aday[i]) continue;
        const Ent& e = g_e[i];
        off += snprintf(buf + off, sizeof(buf) - (size_t)off,
                        "%s0x%llX:0x%X:%.0f:(%.0f,%.0f,%.0f):%s",
                        shown ? "," : "",
                        (unsigned long long)e.ptr, (unsigned)e.flags,
                        e.camDist, e.p[0], e.p[1], e.p[2], e.name);
        shown++;
    }
    e15_log("[Z5] oyuncu=(%s)", buf);
}

/* ================= Z4: bayrak yazma (yalniz oyuncular) ================= */
static int g_y4_yazilan = 0, g_y4_temizlenen = 0, g_y4_bit = 0;
static uint64_t g_y4_yazan[ESP_MAX];
static int g_y4_yazan_n = 0;

static void y4_flags_write(bool espOn)
{
    static ULONGLONG s_lastT = 0;
    ULONGLONG now = GetTickCount64();
    if (s_lastT && (now - s_lastT) < 200) return;
    s_lastT = now;

    g_y4_yazilan = 0; g_y4_temizlenen = 0; g_y4_bit = 0;
    if (g_r2b_gate != 1) return;

    uint64_t cur[ESP_MAX];
    int curN = 0;
    for (int i = 0; i < g_nE; i++) {
        if (g_aday[i]) cur[curN++] = g_e[i].ptr;
    }

    int hata = 0;
    __try {
        /* Onceki tur yazilan ve artik aday olmayan oyuncu dugumlerini temizle. */
        for (int j = 0; j < g_y4_yazan_n; j++) {
            uint64_t p = g_y4_yazan[j];
            if (!p) continue;
            bool inCur = false;
            for (int k = 0; k < curN; k++) if (cur[k] == p) { inCur = true; break; }
            if (inCur) continue;
            bool fok = false;
            uint32_t flags = lread32((uintptr_t)p + E1_OFS_FLAGS, &fok);
            if (!fok) continue;
            if (flags & E1_FLAG_WH) {
                uint32_t want = flags & ~E1_FLAG_WH;
                if (lwrite((uintptr_t)p + E1_OFS_FLAGS, &want, 4)) g_y4_temizlenen++;
            }
        }

        /* Aktif oyuncu adaylarina yaz / temizle. */
        for (int k = 0; k < curN; k++) {
            uintptr_t ep = (uintptr_t)cur[k];
            if (!ep) { hata++; continue; }
            bool fok = false;
            uint32_t flags = lread32(ep + E1_OFS_FLAGS, &fok);
            if (!fok) { hata++; continue; }
            if (flags & E1_FLAG_WH) g_y4_bit++;

            uint32_t want = espOn ? (flags | E1_FLAG_WH) : (flags & ~E1_FLAG_WH);
            if (want == flags) continue;
            if (lwrite(ep + E1_OFS_FLAGS, &want, 4)) {
                if (espOn) g_y4_yazilan++; else g_y4_temizlenen++;
            } else {
                hata++;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { hata++; }
    (void)hata;

    g_y4_yazan_n = 0;
    if (espOn) {
        for (int k = 0; k < curN && k < ESP_MAX; k++) g_y4_yazan[g_y4_yazan_n++] = cur[k];
    }
}

/* ================= H2: matViewProj projeksiyon yolu =================
   Satir-vektor (v*M) once denenir; kabul kosulu kamera ve ileri
   noktasi merkeze <5 px, sag/yukari yon testleri dogru. Olmazsa
   sutun-vektor (M*v), o da olmazsa eski V*P satir-vektor yolu. */
static int   g_h2_mode = 0;      /* 0 yok, 1 vp (satir), 2 mv (sutun), 3 eski */
static float g_h2_merkez = 9999.f;
static bool  g_h2_yon = false;
static const char* g_h2_yol = "yok";

static void h2_cam_from_view(const float V[16], float cam[3],
                             float fwd[3], float right[3], float up[3])
{
    cam[0] = -(V[12] * V[0] + V[13] * V[1] + V[14] * V[2]);
    cam[1] = -(V[12] * V[4] + V[13] * V[5] + V[14] * V[6]);
    cam[2] = -(V[12] * V[8] + V[13] * V[9] + V[14] * V[10]);
    fwd[0] = V[2];  fwd[1] = V[6];  fwd[2] = V[10];
    right[0] = V[0]; right[1] = V[4]; right[2] = V[8];
    up[0] = V[1];    up[1] = V[5];    up[2] = V[9];
}

static bool h2_project(const float M[16], const float p[3], bool column,
                       float vpX, float vpY, float vpW, float vpH,
                       float& sx, float& sy)
{
    float v[4] = { p[0], p[1], p[2], 1.f };
    float c[4] = { 0.f, 0.f, 0.f, 0.f };
    if (!column) {
        for (int j = 0; j < 4; j++) {
            float s = 0.f;
            for (int i = 0; i < 4; i++) s += v[i] * M[i * 4 + j];
            c[j] = s;
        }
    } else {
        for (int i = 0; i < 4; i++) {
            float s = 0.f;
            for (int j = 0; j < 4; j++) s += M[i * 4 + j] * v[j];
            c[i] = s;
        }
    }
    if (!isfinite(c[0]) || !isfinite(c[1]) || !isfinite(c[2]) || !isfinite(c[3])) return false;
    if (!(c[3] > 0.01f)) return false;
    float nx = c[0] / c[3];
    float ny = c[1] / c[3];
    if (!isfinite(nx) || !isfinite(ny)) return false;
    sx = vpX + (nx * 0.5f + 0.5f) * vpW;
    sy = vpY + (1.f - (ny * 0.5f + 0.5f)) * vpH;
    if (!isfinite(sx) || !isfinite(sy)) return false;
    if (sx < -1.e5f || sx > 1.e5f || sy < -1.e5f || sy > 1.e5f) return false;
    return true;
}

struct H2Test {
    bool ok;
    float merkez;
    bool yon;
};

static H2Test h2_test_matrix(const float M[16], bool column,
                             const float cam[3], const float fwd[3],
                             const float right[3], const float up[3],
                             float vpX, float vpY, float vpW, float vpH)
{
    H2Test r{ false, 9999.f, false };
    const float cx = vpX + vpW * 0.5f;
    const float cy = vpY + vpH * 0.5f;
    float p1[3] = { cam[0] + fwd[0], cam[1] + fwd[1], cam[2] + fwd[2] };
    float p500[3] = { cam[0] + fwd[0] * 500.f, cam[1] + fwd[1] * 500.f, cam[2] + fwd[2] * 500.f };
    float x1 = 0.f, y1 = 0.f, x2 = 0.f, y2 = 0.f;
    if (!h2_project(M, p1, column, vpX, vpY, vpW, vpH, x1, y1)) return r;
    if (!h2_project(M, p500, column, vpX, vpY, vpW, vpH, x2, y2)) return r;
    float d1 = sqrtf((x1 - cx) * (x1 - cx) + (y1 - cy) * (y1 - cy));
    float d2 = sqrtf((x2 - cx) * (x2 - cx) + (y2 - cy) * (y2 - cy));
    if (!isfinite(d1) || !isfinite(d2)) return r;
    r.merkez = (d1 > d2) ? d1 : d2;
    if (r.merkez >= 5.f) return r;

    float pr[3] = { p500[0] + right[0] * 100.f, p500[1] + right[1] * 100.f, p500[2] + right[2] * 100.f };
    float nr[3] = { p500[0] - right[0] * 100.f, p500[1] - right[1] * 100.f, p500[2] - right[2] * 100.f };
    float pu[3] = { p500[0] + up[0] * 100.f, p500[1] + up[1] * 100.f, p500[2] + up[2] * 100.f };
    float nu[3] = { p500[0] - up[0] * 100.f, p500[1] - up[1] * 100.f, p500[2] - up[2] * 100.f };
    float xr1 = 0.f, yr1 = 0.f, xr2 = 0.f, yr2 = 0.f;
    float xu1 = 0.f, yu1 = 0.f, xu2 = 0.f, yu2 = 0.f;
    if (!h2_project(M, pr, column, vpX, vpY, vpW, vpH, xr1, yr1)) return r;
    if (!h2_project(M, nr, column, vpX, vpY, vpW, vpH, xr2, yr2)) return r;
    if (!h2_project(M, pu, column, vpX, vpY, vpW, vpH, xu1, yu1)) return r;
    if (!h2_project(M, nu, column, vpX, vpY, vpW, vpH, xu2, yu2)) return r;
    const bool rightOk = (xr1 > xr2 + 5.f);
    const bool upOk = (yu1 < yu2 - 5.f);
    r.yon = rightOk && upOk;
    r.ok = r.yon;
    return r;
}

/* ================= W2S =================
   Secilen yola gore satir-vektor (v*M) veya sutun-vektor (M*v).
   Konum olceksiz dunya birimi; ekran D3D viewport olculeriyle eslenir. */
static bool e15_matrix(float vp[16], float vpX, float vpY, float vpW, float vpH)
{
    g_h2_mode = 0;
    g_h2_yol = "yok";
    g_h2_merkez = 9999.f;
    g_h2_yon = false;

    uint64_t ev = e15_ev_addr();
    uint64_t viewPtr = g_r2b_view, projPtr = g_r2b_proj, mvpPtr = g_r2b_mvp;
    if (ev) {
        bool ok = false;
        uint32_t p = lread32((uintptr_t)(ev + E1_EV_MATVIEW), &ok);
        if (ok && p >= 0x10000) viewPtr = p;
        p = lread32((uintptr_t)(ev + E1_EV_MATPROJ), &ok);
        if (ok && p >= 0x10000) projPtr = p;
        p = lread32((uintptr_t)(ev + E1_EV_MATVIEWPROJ), &ok);
        if (ok && p >= 0x10000) mvpPtr = p;
    }
    g_r2b_mvp = mvpPtr;

    float V[16], P[16], M[16];
    bool haveV = viewPtr && lread((uintptr_t)viewPtr, V, sizeof(V)) && e15_valid_view(V);
    bool haveP = projPtr && lread((uintptr_t)projPtr, P, sizeof(P)) && e15_valid_proj(P);
    bool haveM = mvpPtr && lread((uintptr_t)mvpPtr, M, sizeof(M));
    if (haveM) {
        bool any = false;
        for (int i = 0; i < 16; i++) {
            if (!isfinite(M[i])) { any = false; haveM = false; break; }
            if (M[i] != 0.f) any = true;
        }
        if (!any) haveM = false;
    }

    float cam[3], fwd[3], right[3], up[3];
    if (haveV) {
        h2_cam_from_view(V, cam, fwd, right, up);
        for (int i = 0; i < 3; i++) {
            if (!isfinite(cam[i]) || !isfinite(fwd[i]) ||
                !isfinite(right[i]) || !isfinite(up[i])) {
                haveV = false;
                break;
            }
        }
    }

    if (haveM && haveV) {
        H2Test tr = h2_test_matrix(M, false, cam, fwd, right, up, vpX, vpY, vpW, vpH);
        if (tr.ok) {
            memcpy(vp, M, sizeof(float) * 16);
            g_h2_mode = 1;
            g_h2_yol = "vp";
            g_h2_merkez = tr.merkez;
            g_h2_yon = tr.yon;
            return true;
        }
        H2Test tc = h2_test_matrix(M, true, cam, fwd, right, up, vpX, vpY, vpW, vpH);
        if (tc.ok) {
            memcpy(vp, M, sizeof(float) * 16);
            g_h2_mode = 2;
            g_h2_yol = "mv";
            g_h2_merkez = tc.merkez;
            g_h2_yon = tc.yon;
            return true;
        }
    }

    if (!haveV || !haveP) return false;
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            float s = 0.f;
            for (int k = 0; k < 4; k++) s += V[i * 4 + k] * P[k * 4 + j];
            vp[i * 4 + j] = s;
        }
    }
    g_h2_mode = 3;
    g_h2_yol = "eski";
    H2Test te = h2_test_matrix(vp, false, cam, fwd, right, up, vpX, vpY, vpW, vpH);
    g_h2_merkez = te.merkez;
    g_h2_yon = te.yon;
    return true;
}

static bool e15_w2s(const float vp[16], const float p[3],
                    float vpX, float vpY, float vpW, float vpH, ImVec2& o)
{
    float v[4] = { p[0], p[1], p[2], 1.f };
    float c[4];
    if (g_h2_mode == 2) {
        for (int i = 0; i < 4; i++) {
            float s = 0.f;
            for (int j = 0; j < 4; j++) s += vp[i * 4 + j] * v[j];
            c[i] = s;
        }
    } else {
        for (int j = 0; j < 4; j++) {
            float s = 0.f;
            for (int i = 0; i < 4; i++) s += v[i] * vp[i * 4 + j];
            c[j] = s;
        }
    }
    if (!isfinite(c[0]) || !isfinite(c[1]) || !isfinite(c[2]) || !isfinite(c[3])) return false;
    if (!(c[3] > 0.01f)) return false;

    float nx = c[0] / c[3];
    float ny = c[1] / c[3];
    if (!isfinite(nx) || !isfinite(ny)) return false;

    float sx = vpX + (nx * 0.5f + 0.5f) * vpW;
    float sy = vpY + (1.f - (ny * 0.5f + 0.5f)) * vpH;
    if (!isfinite(sx) || !isfinite(sy)) return false;
    if (sx < -1.e5f || sx > 1.e5f || sy < -1.e5f || sy > 1.e5f) return false;

    o.x = sx;
    o.y = sy;
    return true;
}

/* ================= K3: kafa ustu avatar dokusu =================
   D3DXCreateTextureFromFileExA d3dx9_*.dll'den dinamik cozulur.
   Doku yol degisince veya cihaz kaybinda birakilip yeniden yuklenir. */
typedef HRESULT (WINAPI *PFN_D3DXCreateTextureFromFileExA)(
    IDirect3DDevice9* pDevice, LPCSTR pSrcFile, UINT Width, UINT Height,
    UINT MipLevels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool,
    DWORD Filter, DWORD MipFilter, D3DCOLOR ColorKey, void* pSrcInfo,
    void* pPalette, LPDIRECT3DTEXTURE9* ppTexture);

static HMODULE g_d3dx_mod = nullptr;
static PFN_D3DXCreateTextureFromFileExA g_d3dx_create = nullptr;
static bool g_d3dx_tried = false;

static LPDIRECT3DTEXTURE9 g_avatar_tex = nullptr;
static bool g_avatar_tex_ok = false;
static bool g_avatar_tex_attempted = false;
static char g_avatar_tex_path[260] = { 0 };
static IDirect3DDevice9* g_avatar_dev = nullptr;

static void avatar_tex_drop(void)
{
    if (g_avatar_tex) {
        __try { g_avatar_tex->Release(); }
        __except (EXCEPTION_EXECUTE_HANDLER) { }
        g_avatar_tex = nullptr;
    }
    g_avatar_tex_ok = false;
    g_avatar_tex_attempted = false;
    g_avatar_tex_path[0] = 0;
}

static void avatar_tex_release_all(void)
{
    avatar_tex_drop();
    g_avatar_dev = nullptr;
}

static IDirect3DDevice9* avatar_device(void)
{
    uint64_t ev = e15_ev_addr();
    if (!ev) return nullptr;
    bool ok = false;
    uint32_t p = lread32((uintptr_t)(ev + E1_EV_PD3DDEV), &ok);
    if (!ok || p < 0x10000) return nullptr;
    return (IDirect3DDevice9*)(uintptr_t)p;
}

static bool avatar_d3dx_ready(void)
{
    if (g_d3dx_create) return true;
    if (g_d3dx_tried) return false;
    g_d3dx_tried = true;
    char name[32];
    for (int v = 43; v >= 24; v--) {
        snprintf(name, sizeof(name), "d3dx9_%d.dll", v);
        HMODULE hm = LoadLibraryA(name);
        if (!hm) continue;
        FARPROC fp = GetProcAddress(hm, "D3DXCreateTextureFromFileExA");
        if (fp) {
            g_d3dx_mod = hm;
            g_d3dx_create = (PFN_D3DXCreateTextureFromFileExA)fp;
            return true;
        }
        FreeLibrary(hm);
    }
    return false;
}

static void avatar_ensure_texture(bool devLost)
{
    if (devLost) return;
    IDirect3DDevice9* dev = avatar_device();
    if (!dev) {
        if (g_avatar_dev || g_avatar_tex) avatar_tex_release_all();
        return;
    }
    if (g_avatar_dev != dev) {
        avatar_tex_release_all();
        g_avatar_dev = dev;
    }
    const char* path = cfg.avatarPath;
    if (!path || !*path) {
        if (g_avatar_tex || g_avatar_tex_attempted) avatar_tex_drop();
        return;
    }
    if (g_avatar_tex_attempted &&
        strncmp(g_avatar_tex_path, path, sizeof(g_avatar_tex_path) - 1) == 0)
        return;
    if (g_avatar_tex || g_avatar_tex_attempted) avatar_tex_drop();
    strncpy(g_avatar_tex_path, path, sizeof(g_avatar_tex_path) - 1);
    g_avatar_tex_path[sizeof(g_avatar_tex_path) - 1] = 0;
    g_avatar_tex_attempted = true;
    g_avatar_tex_ok = false;
    if (!avatar_d3dx_ready()) return;

    LPDIRECT3DTEXTURE9 tex = nullptr;
    HRESULT hr = E_FAIL;
    __try {
        hr = g_d3dx_create(dev, g_avatar_tex_path,
                           (UINT)-1, (UINT)-1, (UINT)-1, 0,
                           D3DFMT_UNKNOWN, D3DPOOL_MANAGED,
                           (DWORD)-1, (DWORD)-1, 0,
                           nullptr, nullptr, &tex);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        hr = E_FAIL;
        tex = nullptr;
    }
    if (SUCCEEDED(hr) && tex) {
        g_avatar_tex = tex;
        g_avatar_tex_ok = true;
    } else {
        if (tex) {
            __try { tex->Release(); }
            __except (EXCEPTION_EXECUTE_HANDLER) { }
        }
        g_avatar_tex = nullptr;
        g_avatar_tex_ok = false;
    }
}

/* ================= cihaz kaybi ================= */
static int  g_device_lost_count = 0;
static bool g_dev_lost_skip = false;

void esp_e15_device_reset(void)
{
    g_device_lost_count++;
    g_dev_lost_skip = true;
    avatar_tex_release_all();
}

/* ================= offset anahtari bilgi logu ================= */
static void load_offsets_key(void)
{
    static bool loaded = false;
    if (loaded) return;
    loaded = true;

    HMODULE hm = GetModuleHandleA("acknex.dll");
    if (!hm) return;
    MODULEINFO mi;
    if (!K32GetModuleInformation(GetCurrentProcess(), hm, &mi, sizeof(mi))) return;
    uint64_t size = (uint64_t)mi.SizeOfImage;

    FILE* f = fopen("C:\\zula\\offsets.ini", "r");
    if (!f) {
        e15_log("[R2c] offsets.ini yok (size=0x%llX)", (unsigned long long)size);
        return;
    }
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "acknex_ver=", 11) != 0) continue;
        char* val = line + 11;
        while (*val == ' ' || *val == '\t') val++;
        char* end = val;
        while (*end && *end != '\r' && *end != '\n' && *end != ' ' && *end != '\t') end++;
        *end = '\0';
        if (!val[0]) continue;
        /* Format: FileVersion_SizeOfImage[_suffix]; SizeOfImage ilk '_' ile
           sonraki '_' (veya satir sonu) arasindaki hex parcadir. */
        const char* us = strchr(val, '_');
        uint64_t keySize = 0;
        bool parsed = false;
        if (us && us[1]) {
            char* endp = NULL;
            keySize = _strtoui64(us + 1, &endp, 16);
            parsed = (endp && endp != us + 1 && (*endp == '\0' || *endp == '_'));
        }
        if (parsed && keySize == size)
            e15_log("[R2c] anahtar=%s (SizeOfImage=0x%llX eslesti)", val, (unsigned long long)size);
        else
            e15_log("[R2c] anahtar REDDEDILDI: %s (beklenen=0x%llX anahtar=0x%llX)",
                    val, (unsigned long long)size, (unsigned long long)keySize);
    }
    fclose(f);
}

/* ================= E-ESP1 cizim katmani =================
   Yalniz cizim: projeksiyon (e15_matrix/e15_w2s) ve aday suzgeci
   (z_select_candidates) DEGISMEZ.
   Govde geometrisi: konum kafada -> kutu ustu = pos + 10 birim,
   alt = ust - 175 birim asagi, genislik = 0.50 * yukseklik.
   Piksel yuksekligi 8*S altinda ise kutu yerine 3px nokta + isim.
   Her oge ayri anahtara bagli: kutu, dolgu, snapline, isim, mesafe, hp. */

float g_e15_last_ms = 0.f;
int   g_e15_nodes   = 0;
int   g_e15_drawn   = 0;

int   g_e15_stat_proj=0, g_e15_stat_box=0, g_e15_stat_fill=0, g_e15_stat_snap=0;
int   g_e15_stat_name=0, g_e15_stat_dist=0, g_e15_stat_hp=0, g_e15_stat_hp_valid=0;
int   g_e15_stat_dot=0, g_e15_stat_head=0, g_e15_stat_shadow=0, g_e15_stat_dash=0;
int   g_e15_stat_team=0, g_e15_stat_enemy=0, g_e15_stat_unk=0, g_e15_stat_noviz=0;
int   g_e15_stat_circle=0, g_e15_stat_cross=0, g_e15_stat_mono=0;
int   g_e15_stat_weapon=0, g_e15_stat_arrow=0, g_e15_stat_aim=0;
int   g_e15_stat_aim_circle=0, g_e15_stat_filt_enemy=0, g_e15_stat_filt_team=0;
int   g_e15_stat_filt_self=0, g_e15_stat_visfade=0, g_e15_stat_behind=0;
int   g_e15_stat_hud=0, g_e15_stat_hidemenu=0;
int   g_e15_reads_s=0, g_e15_aim_target_ok=0;
float g_e15_stat_thick=0.f, g_e15_stat_font=0.f, g_e15_stat_namew=0.f;
float g_e15_stat_circle_r=0.f, g_e15_stat_cross_len=0.f, g_e15_stat_cross_gap=0.f;
float g_e15_stat_h_near=0.f, g_e15_stat_h_far=0.f;
float g_e15_stat_aim_r=0.f;

static bool g_e15_force_calib = false;

void esp_e15_force_calib_log(void)
{
    g_e15_force_calib = true;
}

static const float E15_SNAP_ALPHA = 0.35f;
static const float E15_FILL_ALPHA = 0.08f;
static const float E15_BODY_TOP = 10.f;    /* pos + 10 birim (yukari) */

/* G2: dinamik kutu H ve genislik orani; cfg.boxH/cfg.boxRatio slider,
   cfg.boxAuto acikken H_tahmin = 1.08*(kamera_z - pos_z) 40..400. */
static float g_g2_h_est = 210.f;
static float g_g2_h_used = 210.f;
static float g_g2_ratio_used = 0.42f;
static bool  g_g2_est_logged = false;

struct DrawItem {
    int idx;
    float dist;
    ImVec2 top;
    ImVec2 bot;
    float topY;
    float botY;
    float h;
    float halfW;
};

/* ================= K1: entity sinir alani taramasi =================
   Dugumde 0x00..0x400 arasi 6 ardisik float: min_x,max_x,min_y,max_y,
   min_z,max_z. Her eksende min<max, x/y span 1..500, z span 80..400.
   En az 6 dugumde tutan ve ayni modelde +-25% tutarli offset secilir. */
static uint32_t g_bounds_ofs = 0;
static int g_bounds_tutan = 0;
static int g_bounds_model_tutarli = 0;
static bool g_bounds_scanned = false;
static ULONGLONG g_bounds_last_scan = 0;

static bool e15_bounds_valid(const float b[6])
{
    for (int i = 0; i < 6; i++) if (!isfinite(b[i])) return false;
    if (!(b[0] < b[1] && b[2] < b[3] && b[4] < b[5])) return false;
    const float sx = b[1] - b[0];
    const float sy = b[3] - b[2];
    const float sz = b[5] - b[4];
    if (sx < 1.f || sx > 500.f) return false;
    if (sy < 1.f || sy > 500.f) return false;
    if (sz < 80.f || sz > 400.f) return false;
    return true;
}

static bool e15_bounds_read(const Ent& e, float b[6])
{
    if (!g_bounds_ofs || !e.ptr) return false;
    if (!lread((uintptr_t)e.ptr + g_bounds_ofs, b, 6 * sizeof(float))) return false;
    return e15_bounds_valid(b);
}

struct BoundsGroup {
    char name[48];
    float b[6];
    int count;
};
static BoundsGroup g_bounds_groups[ESP_MAX];

static bool k1_bounds_consistent(int off)
{
    int gn = 0;
    for (int i = 0; i < g_nE; i++) {
        const Ent& e = g_e[i];
        if (!e.ptr || !e.name[0]) continue;
        float b[6];
        if (!lread((uintptr_t)e.ptr + (uintptr_t)off, b, sizeof(b))) continue;
        if (!e15_bounds_valid(b)) continue;
        int gi = -1;
        for (int k = 0; k < gn; k++) {
            if (strncmp(g_bounds_groups[k].name, e.name, 47) == 0) { gi = k; break; }
        }
        if (gi < 0) {
            if (gn >= ESP_MAX) continue;
            gi = gn++;
            memset(&g_bounds_groups[gi], 0, sizeof(g_bounds_groups[gi]));
            strncpy(g_bounds_groups[gi].name, e.name,
                    sizeof(g_bounds_groups[gi].name) - 1);
            memcpy(g_bounds_groups[gi].b, b, sizeof(b));
            g_bounds_groups[gi].count = 1;
        } else {
            for (int k = 0; k < 6; k++) {
                const float ref = g_bounds_groups[gi].b[k];
                const float tol = 0.25f * (fabsf(ref) > 1.f ? fabsf(ref) : 1.f);
                if (fabsf(b[k] - ref) > tol) return false;
            }
            g_bounds_groups[gi].count++;
        }
    }
    /* Ayni modelde karsilastirilabilir dugum varsa hepsi +-25% icinde
       kaldi; hic tekrar yoksa ihlal yok sayilir. */
    return true;
}

static void k1_bounds_update(void)
{
    const ULONGLONG now = GetTickCount64();
    if (g_bounds_scanned && (now - g_bounds_last_scan) < 2000) return;
    g_bounds_scanned = true;
    g_bounds_last_scan = now;

    g_bounds_ofs = 0;
    g_bounds_tutan = 0;
    g_bounds_model_tutarli = 0;
    if (g_nE < 6) return;

    static int counts[257];
    memset(counts, 0, sizeof(counts));
    static float blk[0x400 / 4 + 6];
    const size_t blkBytes = 0x400 + 24;
    for (int i = 0; i < g_nE; i++) {
        const Ent& e = g_e[i];
        if (!e.ptr) continue;
        if (!lread((uintptr_t)e.ptr, blk, blkBytes)) continue;
        for (int oi = 0; oi <= 0x400 / 4; oi++) {
            if (e15_bounds_valid(&blk[oi])) counts[oi]++;
        }
    }
    int cand[257], cn = 0;
    for (int oi = 0; oi <= 0x400 / 4; oi++)
        if (counts[oi] >= 6) cand[cn++] = oi;
    if (cn == 0) return;
    for (int a = 1; a < cn; a++) {
        const int v = cand[a];
        int b = a - 1;
        while (b >= 0 && counts[cand[b]] < counts[v]) {
            cand[b + 1] = cand[b];
            b--;
        }
        cand[b + 1] = v;
    }
    g_bounds_ofs = (uint32_t)(cand[0] * 4);
    g_bounds_tutan = counts[cand[0]];
    g_bounds_model_tutarli = 0;
    for (int a = 0; a < cn && a < 64; a++) {
        const int off = cand[a] * 4;
        if (k1_bounds_consistent(off)) {
            g_bounds_ofs = (uint32_t)off;
            g_bounds_tutan = counts[cand[a]];
            g_bounds_model_tutarli = 1;
            return;
        }
    }
}

/* K2/K3 kanit durumu */
static bool g_k2_path_bounds = false;
static int  g_k2_bounds_items = 0, g_k2_fallback_items = 0;
static int  g_avatar_drawn = 0;
static float g_avatar_last_size = 28.f;

/* E-ESP1 renkleri: dusman #EF4444, takim #4ADE80, bilinmeyen #8B5CF6 */
static const int kE15Enemy[3] = { 0xEF, 0x44, 0x44 };
static const int kE15Team[3]  = { 0x4A, 0xDE, 0x80 };
static const int kE15Unk[3]   = { 0x8B, 0x5C, 0xF6 };
static const uint32_t E15_TEAM_BIT = 0x100u;   /* +0x34: takim biti adayi */
static const uint32_t E15_VIS_BIT  = 0x200u;   /* +0x34: gorunurluk bayragi */

static uint32_t g_e15_hp_ofs = 0x74;           /* can alani (Z6 tani ile dogrulanir) */

enum E15Kind { E15_UNK = 0, E15_ENEMY = 1, E15_TEAM = 2 };

static ImU32 e15_rgba(const int c[3], int a)
{
    return IM_COL32(c[0], c[1], c[2], a);
}

static const int* e15_kind_rgb(int kind)
{
    if (kind == E15_ENEMY) return kE15Enemy;
    if (kind == E15_TEAM)  return kE15Team;
    return kE15Unk;
}

static bool e15_hp_read(const Ent& e, int32_t* out)
{
    if (!out || !g_e15_hp_ofs || !e.ptr) return false;
    int32_t v = 0;
    if (!lread((uintptr_t)e.ptr + g_e15_hp_ofs, &v, sizeof(v))) return false;
    if (v <= 0 || v > 200) return false;
    *out = v;
    return true;
}

static void e15_short_name(const char* src, char* out, size_t n)
{
    if (!out || n < 2) return;
    out[0] = 0;
    if (!src || !*src) return;
    const char* p = src;
    if (strncmp(p, "CHAR_", 5) == 0) p += 5;
    size_t i = 0;
    while (*p && i + 1 < n) {
        if (*p == '_' || *p == '.') break;
        out[i++] = (char)*p++;
    }
    out[i] = 0;
    if (!out[0]) snprintf(out, n, "?");
}

static ImVec2 e15_text_size(float base, const char* s)
{
    const float us = ui::S > 0.05f ? ui::S : 1.f;
    if (!ui::f11) return ImGui::CalcTextSize(s ? s : "");
    ImGui::PushFont(ui::f11, base * us);
    ImVec2 sz = ImGui::CalcTextSize(s ? s : "");
    ImGui::PopFont();
    return sz;
}

static void e15_text(ImDrawList* dl, float base, ImVec2 pos, ImU32 col,
                     const char* s)
{
    if (!s || !*s) return;
    const float us = ui::S > 0.05f ? ui::S : 1.f;
    if (ui::f11) dl->AddText(ui::f11, base * us, pos, col, s);
    else         dl->AddText(pos, col, s);
}

/* kesik cerceve: gorunurluk bayragi kapaliysa kesikli cizgi */
static void e15_dashed_poly(ImDrawList* dl, const ImVec2* p, int n,
                            ImU32 col, float th, float dash, float gap)
{
    for (int i = 0; i < n; i++) {
        const ImVec2 a = p[i];
        const ImVec2 b = p[(i + 1) % n];
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float len = sqrtf(dx * dx + dy * dy);
        if (len < 0.01f) continue;
        const float ux = dx / len, uy = dy / len;
        float t = 0.f;
        while (t < len) {
            float t2 = t + dash;
            if (t2 > len) t2 = len;
            dl->AddLine({ a.x + ux * t, a.y + uy * t },
                        { a.x + ux * t2, a.y + uy * t2 }, col, th);
            t = t2 + gap;
        }
    }
}

static float e15_p5(void)
{
    if (!g_r2b_proj) return 1.f;
    float P[16];
    if (!lread((uintptr_t)g_r2b_proj, P, sizeof(P))) return 1.f;
    float p5 = P[5];
    if (!isfinite(p5) || p5 < 0.2f || p5 > 5.f) return 1.f;
    return p5;
}

/* Z6: ham entity alani dokumu (HP/takim offset dogrulamasi, 3 sn'de bir).
   Ilk 2 aday + kameraya en yakin PLAYER_BBOX; 0x00..0xFC 4 baytlik. */
static void z6_raw_dump(void)
{
    static ULONGLONG last = 0;
    const ULONGLONG now = GetTickCount64();
    if (last && (now - last) < 3000) return;
    last = now;

    int picks[3] = { -1, -1, -1 };
    int n = 0;
    for (int i = 0; i < g_nE && n < 2; i++) if (g_aday[i]) picks[n++] = i;
    int lb = -1; float ld = 1.e30f;
    for (int i = 0; i < g_nE; i++) {
        if (!g_e[i].isBbox || g_e[i].zeroPos || !g_e[i].hasCamDist) continue;
        if (g_e[i].camDist < ld) { ld = g_e[i].camDist; lb = i; }
    }
    if (lb >= 0 && n < 3) picks[n++] = lb;

    for (int p = 0; p < n; p++) {
        const Ent& e = g_e[picks[p]];
        e15_log("[Z6] ptr=0x%llX name=%s flags=0x%X dist=%.0f p=(%.1f,%.1f,%.1f)",
                (unsigned long long)e.ptr, e.name, e.flags, e.camDist,
                e.p[0], e.p[1], e.p[2]);
        for (int off = 0; off < 0x200; off += 16) {
            int32_t iv[4] = { 0, 0, 0, 0 };
            float fv[4] = { 0.f, 0.f, 0.f, 0.f };
            if (!lread((uintptr_t)e.ptr + off, iv, 16)) break;
            memcpy(fv, iv, 16);
            e15_log("[Z6]  +%02X i=%d,%d,%d,%d f=%.4g,%.4g,%.4g,%.4g",
                    off, iv[0], iv[1], iv[2], iv[3],
                    fv[0], fv[1], fv[2], fv[3]);
        }
    }
}

static void e15_calib_log(const DrawItem* items, int n, float hn, float hf,
                          int mono)
{
    e15_log("A h_yakin=%.1f h_uzak=%.1f mono=%d anahtar=6", hn, hf, mono);
    /* G2 kanit: H, oran, H_tahmin, en yakin/uzak h_px ve mono */
    e15_log("G2 H=%.1f oran=%.2f H_tahmin=%.1f h_yakin=%.1f h_uzak=%.1f mono=%d",
            g_g2_h_used, g_g2_ratio_used, g_g2_h_est, hn, hf, mono);
    int kn = n < 3 ? n : 3;
    for (int j = 0; j < kn; j++) {
        const DrawItem& it = items[j];
        e15_log("[A-KAL] yakin%d h_px=%.1f ust_px=%.1f alt_px=%.1f d=%.0f",
                j + 1, it.h, it.topY, it.botY, it.dist);
        e15_log("[G2-KAL] yakin%d h_px=%.1f ust_px=%.1f alt_px=%.1f d=%.0f",
                j + 1, it.h, it.topY, it.botY, it.dist);
    }
    int kf = n < 3 ? n : 3;
    for (int j = 0; j < kf; j++) {
        const DrawItem& it = items[n - 1 - j];
        e15_log("[A-KAL] uzak%d h_px=%.1f ust_px=%.1f alt_px=%.1f d=%.0f",
                j + 1, it.h, it.topY, it.botY, it.dist);
        e15_log("[G2-KAL] uzak%d h_px=%.1f ust_px=%.1f alt_px=%.1f d=%.0f",
                j + 1, it.h, it.topY, it.botY, it.dist);
    }
}

/* ================= A1-A6: aim (yalniz pan/tilt bellek yazimi) =================
   Giris enjeksiyonu YOK (SendInput/mouse_event kullanilmaz). Her karede
   Present icinde, oyunun kendi fare islemesinden SONRA yalnizca view
   nesnesinin +0x34 (pan) ve +0x38 (tilt) int32 alanlari yazilir.
   Hedef kumesi ESP ile ayni: g_aday[] (CHAR_*MESH*.MDL, self/sifir haric). */
static bool g_aim_input_active = false;
static uint32_t g_aim_last_view = 0;
static uint64_t g_aim_lock_ptr = 0;
static int  g_aim_lock_age = 0;
static bool g_aim_key_prev = false, g_aim_toggle_on = false;

/* A4: tek seferlik isaret dogrulama durumu */
static bool g_aim_calib_done = false;
static int  g_aim_sp = 1, g_aim_st = 1;
static bool g_aim_calib_active = false;
static int  g_aim_calib_pair = 0, g_aim_calib_frames = 0;
static int  g_aim_calib_rises = 0, g_aim_calib_maxrise = 0;
static float g_aim_calib_first = 0.f, g_aim_calib_prev = 0.f, g_aim_calib_last = 0.f;
static float g_aim_best_last = 1.e9f, g_aim_best_first = 0.f;
static int  g_aim_best_sp = 1, g_aim_best_st = 1;

/* G4: yazma dogrulamasi + sayisal arama durumu */
static int  g_aim_wpath = 0;          /* 0 bilinmiyor, 1 = yol A, 2 = yol B */
static int  g_aim_verify_state = 0;   /* 0 yok, 1 pan+0.05 yazildi */
static int  g_aim_verify_wait = 0;
static float g_aim_verify_origPan = 0.f, g_aim_verify_origTilt = 0.f;
static float g_aim_verify_wantPan = 0.f;
static bool g_aim_numeric = false;    /* true: 9x9 sayisal arama modu */
static bool g_aim_g4_logged = false;

static uint32_t g_aim_rng = 0;
static bool g_aim_rng_init = false;

/* A1/A2 proof log zamanlamasi */
static ULONGLONG g_aim_main_log_t = 0;
static uint64_t g_aim_main_log_ptr = 0;

/* A6/A3/A5 son loglanan durumlar */
static bool  g_a6_init = false;
static int   g_a6_aim = -1, g_a6_key = -1, g_a6_mode = -1, g_a6_point = -1;
static float g_a6_fov = -1.f, g_a6_smooth = -1.f, g_a6_maxd = -1.f, g_a6_shake = -1.f;
static bool  g_a3_init = false;
static float g_a3_smooth = -1.f, g_a3_shake = -1.f;
static ULONGLONG g_a5_last = 0;

static float aim_clampf(float v, float lo, float hi)
{
    if (!isfinite(v)) return lo;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static uint32_t aim_rand(void)
{
    if (!g_aim_rng_init) {
        g_aim_rng_init = true;
        g_aim_rng = (uint32_t)GetTickCount64() ^ 0x9E3779B9u;
        if (!g_aim_rng) g_aim_rng = 0x13579BDFu;
    }
    g_aim_rng = g_aim_rng * 1664525u + 1013904223u;
    return g_aim_rng;
}

static float aim_rand_sym(void)
{
    return ((float)(aim_rand() >> 8) / 16777216.f) * 2.f - 1.f;
}

static float aim_wrap_pi(float a)
{
    const float PI = 3.14159265358979f;
    const float TWO = 6.283185307179586f;
    if (!isfinite(a)) return 0.f;
    a = fmodf(a + PI, TWO);
    if (a < 0.f) a += TWO;
    return a - PI;
}

static bool aim_view_ok(uint32_t p)
{
    if (p < 0x10000u) return false;
    bool ok = false;
    uint32_t hdr = lread32((uintptr_t)p, &ok);
    return ok && ((hdr >> 24) == 0x16u);
}

/* Aktif VIEW nesnesi: ActiveView slotu -> render_view -> camera->next -> cache */
static uintptr_t aim_resolve_view(void)
{
    if (!g_acknex_base) return 0;
    uint8_t* base = (uint8_t*)(uintptr_t)g_acknex_base;
    bool ok = false;

    uint32_t v = lread32((uintptr_t)(base + 0x27FFB8), &ok);
    if (ok && aim_view_ok(v)) { g_aim_last_view = v; return (uintptr_t)v; }

    v = lread32((uintptr_t)(base + 0x252090), &ok);
    if (ok && aim_view_ok(v)) { g_aim_last_view = v; return (uintptr_t)v; }

    v = lread32((uintptr_t)(base + 0x252088), &ok);
    if (ok && v >= 0x10000u) {
        uint32_t nx = lread32((uintptr_t)v + 4u, &ok);
        if (ok && aim_view_ok(nx)) { g_aim_last_view = nx; return (uintptr_t)nx; }
    }
    if (g_aim_last_view && aim_view_ok(g_aim_last_view)) return (uintptr_t)g_aim_last_view;
    return 0;
}

/* Mevcut forward: matView sutun 2 (satir-vektor V; clip = v*V*P).
   ESP koordinat duzeni (X, Y_up, Z_horiz). */
static bool aim_view_fwd(float f[3])
{
    if (!g_r2b_view) return false;
    float V[16];
    if (!lread((uintptr_t)g_r2b_view, V, sizeof(V))) return false;
    if (!e15_valid_view(V)) return false;
    float x = V[2], y = V[6], z = V[10];
    float L = sqrtf(x * x + y * y + z * z);
    if (!isfinite(L) || L < 1e-4f) return false;
    f[0] = x / L; f[1] = y / L; f[2] = z / L;
    return true;
}

static bool aim_read_pan_tilt(uintptr_t view, float* pan, float* tilt)
{
    int32_t pi = 0, ti = 0;
    if (!view) return false;
    if (!lread(view + 0x34u, &pi, 4) || !lread(view + 0x38u, &ti, 4)) return false;
    if (pi == (int32_t)0x80000000 || ti == (int32_t)0x80000000) return false;
    float p = (float)pi / 65536.f, t = (float)ti / 65536.f;
    if (!isfinite(p) || !isfinite(t)) return false;
    if (fabsf(t) > 2.0f) return false;
    *pan = p; *tilt = t;
    return true;
}

/* Yalniz 2 int32 yazimi: view+0x34 pan, view+0x38 tilt */
static bool aim_write_pan_tilt(uintptr_t view, int32_t panI, int32_t tiltI)
{
    if (!view) return false;
    bool ok = false;
    __try {
        memcpy((void*)(view + 0x34u), &panI, sizeof(panI));
        memcpy((void*)(view + 0x38u), &tiltI, sizeof(tiltI));
        ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    return ok;
}

/* Hedef nokta: 0 kafa (=pos), 1 gogus (=pos-60 birim), 2 en yakin (kafa/gogus).
   maxAngRad < 0 ise FOV kontrolu atlanir (A4 kilitli hedef olcumu). */
static bool aim_eval_point(const Ent& e, const float cam[3], const float fwd[3],
                           int pointMode, float maxDistU, float maxAngRad,
                           float outPoint[3], float* outDist, float* outAngDeg)
{
    if (e.zeroPos) return false;
    if (!isfinite(e.p[0]) || !isfinite(e.p[1]) || !isfinite(e.p[2])) return false;

    float bestP[3] = { 0.f, 0.f, 0.f };
    float bestAng = 1.e9f, bestDist = 0.f;
    bool found = false;

    int i0 = (pointMode == 1) ? 1 : 0;
    int i1 = (pointMode == 2) ? 1 : i0;
    for (int pi = i0; pi <= i1; pi++) {
        float tp[3] = { e.p[0], e.p[1], e.p[2] };
        if (pi == 1) tp[1] -= 60.f;        /* gogus: kafadan 60 birim asagi */
        float dx = tp[0] - cam[0], dy = tp[1] - cam[1], dz = tp[2] - cam[2];
        float d2 = dx * dx + dy * dy + dz * dz;
        if (!isfinite(d2) || d2 < 1.e-4f) continue;
        float d = sqrtf(d2);
        if (d < 5.f || d > maxDistU) continue;   /* mesafe 5..maks */
        float ux = dx / d, uy = dy / d, uz = dz / d;
        float cs = fwd[0] * ux + fwd[1] * uy + fwd[2] * uz;
        if (cs > 1.f) cs = 1.f;
        if (cs < -1.f) cs = -1.f;
        float ang = acosf(cs);
        if (!isfinite(ang)) continue;
        if (maxAngRad >= 0.f && ang > maxAngRad + 1.e-5f) continue;
        if (!found || ang < bestAng) {
            found = true;
            bestAng = ang; bestDist = d;
            bestP[0] = tp[0]; bestP[1] = tp[1]; bestP[2] = tp[2];
        }
    }
    if (!found) return false;
    outPoint[0] = bestP[0]; outPoint[1] = bestP[1]; outPoint[2] = bestP[2];
    if (outDist) *outDist = bestDist;
    if (outAngDeg) *outAngDeg = bestAng * 57.295779513f;
    return true;
}

static void aim_log_a6_cfg(void)
{
    int aimOn = cfg.aim ? 1 : 0;
    int key = cfg.aimKey;
    int mode = cfg.aimKeyMode;
    int point = cfg.aimPoint;
    float fov = aim_clampf(cfg.aimFovPx, 20.f, 400.f);
    float smooth = aim_clampf(cfg.aimSmoothVal, 0.f, 100.f);
    float maxd = cfg.aimMaxDist;
    if (!isfinite(maxd) || maxd <= 0.f) maxd = 200.f;
    float shake = aim_clampf(cfg.aimShake, 0.f, 10.f);

    if (g_a6_init &&
        g_a6_aim == aimOn && g_a6_key == key && g_a6_mode == mode && g_a6_point == point &&
        fabsf(g_a6_fov - fov) < 0.01f && fabsf(g_a6_smooth - smooth) < 0.01f &&
        fabsf(g_a6_maxd - maxd) < 0.01f && fabsf(g_a6_shake - shake) < 0.01f) return;

    g_a6_init = true;
    g_a6_aim = aimOn; g_a6_key = key; g_a6_mode = mode; g_a6_point = point;
    g_a6_fov = fov; g_a6_smooth = smooth; g_a6_maxd = maxd; g_a6_shake = shake;
    e15_log("A6 anahtar=%d tus=%d fov=%.0f yum=%.0f maks=%.0f nokta=%d titreme=%.1f mod=%d",
            aimOn, key, fov, smooth, maxd, point, shake, mode);
}

static void aim_log_a3_cfg(void)
{
    float smooth = aim_clampf(cfg.aimSmoothVal, 0.f, 100.f);
    float shake = aim_clampf(cfg.aimShake, 0.f, 10.f);
    if (g_a3_init && fabsf(g_a3_smooth - smooth) < 0.01f &&
        fabsf(g_a3_shake - shake) < 0.01f) return;
    g_a3_init = true; g_a3_smooth = smooth; g_a3_shake = shake;
    e15_log("A3 yum=%.0f olubolge=6 titreme=1.5 atlama=8 egri=ok insan=%.1f",
            smooth, 1.5f * (shake / 2.f));
}

static void aim_log_a5(void)
{
    ULONGLONG now = GetTickCount64();
    if (g_a5_last && (now - g_a5_last) < 2000) return;
    g_a5_last = now;
    e15_log("A5 menu=blok gecersiz=blok birak=yerinde fov=basili");
}

/* A3 yumusatma + insansilastirma + 16.16 yazim.
   donus: true = iki int32 yazildi. */
static bool aim_apply_step(uintptr_t view, float panCur, float tiltCur,
                           float panT, float tiltT, int sp, int st,
                           bool calib, int age)
{
    float desiredPan = aim_wrap_pi((float)sp * panT);
    float desiredTilt = aim_clampf((float)st * tiltT, -1.45f, 1.45f);
    float dPan = aim_wrap_pi(desiredPan - panCur);
    float dTilt = desiredTilt - tiltCur;

    int32_t diffP = (int32_t)lroundf(dPan * 65536.f);
    int32_t diffT = (int32_t)lroundf(dTilt * 65536.f);
    /* Olu bolge: her iki eksen farki da 6 birimden kucukse yazilmaz. */
    if (abs((int)diffP) < 6 && abs((int)diffT) < 6) return false;

    /* Rastgele atlama: %8 olasilikla kare atlanir. */
    if ((aim_rand() % 100u) < 8u) return false;

    float sm = aim_clampf(cfg.aimSmoothVal, 0.f, 100.f);
    /* Yumusatma 0 = aninda (faktor 1), 100 = en yavas (faktor ~0.02). */
    float factor = 1.f - sm / 100.f;
    if (factor < 0.02f) factor = 0.02f;
    if (calib) {
        if (factor < 0.35f) factor = 0.35f;
        if (factor > 0.80f) factor = 0.80f;
    }
    /* Hiz egrisi: ilk 3 karede step %60, sonra tam. */
    if (age < 3) factor *= 0.60f;

    float np = aim_wrap_pi(panCur + dPan * factor);
    float nt = aim_clampf(tiltCur + dTilt * factor, -1.45f, 1.45f);
    int32_t panI = (int32_t)lroundf(np * 65536.f);
    int32_t tiltI = (int32_t)lroundf(nt * 65536.f);

    /* Titreme: her yazima +/-1.5 birim (aimShake=2 varsayilaninda). */
    float shake = aim_clampf(cfg.aimShake, 0.f, 10.f);
    float amp = 1.5f * (shake / 2.f);
    if (amp > 0.f) {
        panI += (int32_t)lroundf(aim_rand_sym() * amp);
        tiltI += (int32_t)lroundf(aim_rand_sym() * amp);
    }
    if (abs((int)panI) > 100000000 || abs((int)tiltI) > 100000000) return false;
    return aim_write_pan_tilt(view, panI, tiltI);
}

/* G4: sayisal arama - mevcut pan/tilt etrafinda +/-0.4 rad, 9x9 izgara.
   Hedef yonune (ux,uy,uz) en kucuk acisal hatayi veren aciyi secer. */
static bool aim_numeric_search(float panCur, float tiltCur,
                               float ux, float uy, float uz,
                               float* outPan, float* outTilt, float* outErrDeg)
{
    float bestErr = 1.e9f;
    float bp = panCur, bt = tiltCur;
    for (int iy = 0; iy < 9; iy++) {
        float p = aim_wrap_pi(panCur + (-0.4f + 0.1f * (float)iy));
        for (int ix = 0; ix < 9; ix++) {
            float t = tiltCur + (-0.4f + 0.1f * (float)ix);
            if (t > 1.45f) t = 1.45f;
            if (t < -1.45f) t = -1.45f;
            float ct = cosf(t), st = sinf(t);
            /* ESP (X, Y_up, Z_horiz): pan=atan2(Z,X), tilt=-asin(Y) */
            float fx = cosf(p) * ct;
            float fy = -st;
            float fz = sinf(p) * ct;
            float dot = fx * ux + fy * uy + fz * uz;
            if (dot > 1.f) dot = 1.f;
            if (dot < -1.f) dot = -1.f;
            float ang = acosf(dot);
            if (!isfinite(ang)) continue;
            if (ang < bestErr) { bestErr = ang; bp = p; bt = t; }
        }
    }
    if (!isfinite(bestErr)) return false;
    *outPan = bp;
    *outTilt = bt;
    if (outErrDeg) *outErrDeg = bestErr * 57.295779513f;
    return true;
}

static void aim_log_g4(char path, int sp, int st, float once, float sonra, bool arama)
{
    g_aim_g4_logged = true;
    e15_log("G4 yol=%c isaret=(%+d,%+d) hata_once=%.3f hata_sonra=%.3f arama=%s",
            path, sp, st, once, sonra, arama ? "kullanildi" : "yok");
}

static void aim_tick(bool matOk, float vpX, float vpY, float vpW, float vpH)
{
    (void)vpX; (void)vpY;
    if (!g_aim_rng_init) aim_rand();

    aim_log_a6_cfg();
    aim_log_a3_cfg();

    int key = cfg.aimKey;
    bool keyDown = false;
    if (key > 0 && key <= 0xFE) keyDown = (GetAsyncKeyState(key) & 0x8000) != 0;
    const bool menu = (g_open != false);

    if (!cfg.aim || menu) {
        g_aim_toggle_on = false;
    } else if (cfg.aimKeyMode == 1) {
        if (keyDown && !g_aim_key_prev) g_aim_toggle_on = !g_aim_toggle_on;
    } else {
        g_aim_toggle_on = false;
    }
    bool active;
    if (cfg.aimKeyMode == 1) active = cfg.aim && !menu && g_aim_toggle_on;
    else active = cfg.aim && !menu && keyDown;
    g_aim_key_prev = keyDown;
    g_aim_input_active = active;

    if (cfg.aim) aim_log_a5();

    /* A5: tus basili degil / menu acik -> hic yazim yok, kamera yerinde kalir. */
    if (!active) {
        if (g_aim_verify_state == 1 && g_aim_last_view) {
            aim_write_pan_tilt((uintptr_t)g_aim_last_view,
                               (int32_t)lroundf(g_aim_verify_origPan * 65536.f),
                               (int32_t)lroundf(g_aim_verify_origTilt * 65536.f));
        }
        g_aim_verify_state = 0;
        g_aim_verify_wait = 0;
        g_aim_lock_ptr = 0;
        g_aim_lock_age = 0;
        g_aim_calib_active = false;
        g_aim_calib_frames = 0;
        return;
    }

    float fwd[3];
    if (!matOk || !g_cam_ok || !aim_view_fwd(fwd)) {
        return;
    }
    uintptr_t view = aim_resolve_view();
    if (!view) return;
    float panCur = 0.f, tiltCur = 0.f;
    if (!aim_read_pan_tilt(view, &panCur, &tiltCur)) return;
    panCur = aim_wrap_pi(panCur);

    /* FOV px -> aci esigi: theta = atan(yaricap_px / odak_px) */
    float us = (ui::S > 0.05f) ? ui::S : 1.f;
    float fovPx = aim_clampf(cfg.aimFovPx, 20.f, 400.f);
    float radiusPx = fovPx * us;
    float p5 = e15_p5();
    if (!isfinite(p5) || p5 < 0.2f || p5 > 12.f) p5 = 2.f;
    float focalPx = p5 * vpH * 0.5f;
    if (!(focalPx > 1.f)) focalPx = 1.f;
    float fovRad = atan2f(radiusPx, focalPx);

    float maxM = cfg.aimMaxDist;
    if (!isfinite(maxM) || maxM <= 0.f) maxM = 200.f;
    float maxDistU = maxM * 100.f;
    if (maxDistU < 5.f) maxDistU = 5.f;

    /* Aday taramasi: ayni g_aday kumesi + mesafe 5..maks + FOV */
    int adayCnt = 0;
    int bestIdx = -1;
    float bestAng = 1.e9f, bestDist = 0.f, bestPoint[3] = { 0.f, 0.f, 0.f };
    bool lockOk = false;
    int lockIdx = -1;
    float lockAng = 0.f, lockDist = 0.f, lockPoint[3] = { 0.f, 0.f, 0.f };

    for (int i = 0; i < g_nE; i++) {
        if (!g_aday[i]) continue;
        const Ent& e = g_e[i];
        float p[3], d = 0.f, ang = 0.f;
        bool okFov = aim_eval_point(e, g_cam_pos, fwd, cfg.aimPoint,
                                    maxDistU, fovRad, p, &d, &ang);
        if (okFov) {
            adayCnt++;
            if (ang < bestAng) {
                bestAng = ang; bestIdx = i;
                bestDist = d;
                bestPoint[0] = p[0]; bestPoint[1] = p[1]; bestPoint[2] = p[2];
            }
        }
        if (g_aim_lock_ptr && e.ptr == g_aim_lock_ptr) {
            if (okFov) {
                lockOk = true; lockIdx = i; lockAng = ang; lockDist = d;
                lockPoint[0] = p[0]; lockPoint[1] = p[1]; lockPoint[2] = p[2];
            } else if (!g_aim_calib_done) {
                /* A4 olcumu sirasinda yanlis isaret hedefi FOV disina itebilir;
                   kilitli hedefin 10 kare olcumu tamamlanabilsin. */
                float p2[3], d2 = 0.f, ang2 = 0.f;
                if (aim_eval_point(e, g_cam_pos, fwd, cfg.aimPoint,
                                   maxDistU, -1.f, p2, &d2, &ang2)) {
                    lockOk = true; lockIdx = i; lockAng = ang2; lockDist = d2;
                    lockPoint[0] = p2[0]; lockPoint[1] = p2[1]; lockPoint[2] = p2[2];
                }
            }
        }
    }

    int useIdx = -1;
    float useAng = 0.f, useDist = 0.f, usePoint[3] = { 0.f, 0.f, 0.f };
    if (lockOk) {
        useIdx = lockIdx; useAng = lockAng; useDist = lockDist;
        usePoint[0] = lockPoint[0]; usePoint[1] = lockPoint[1]; usePoint[2] = lockPoint[2];
    } else {
        if (g_aim_lock_ptr) {
            g_aim_lock_ptr = 0;
            g_aim_lock_age = 0;
            if (!g_aim_calib_done) {
                g_aim_calib_active = false;
                g_aim_calib_frames = 0;
            }
        }
        if (bestIdx >= 0) {
            useIdx = bestIdx; useAng = bestAng; useDist = bestDist;
            usePoint[0] = bestPoint[0]; usePoint[1] = bestPoint[1]; usePoint[2] = bestPoint[2];
            g_aim_lock_ptr = g_e[bestIdx].ptr;
            g_aim_lock_age = 0;
            if (!g_aim_calib_done) {
                g_aim_calib_active = false;
                g_aim_calib_frames = 0;
            }
        }
    }
    (void)useDist;

    /* A5: gecerli hedef yoksa yazim yok */
    if (useIdx < 0) return;

    /* A2: dir = hedef_nokta - cam, normalize.
       Ham motor duzeni: x=X, y=Z_horiz (ESP z), z=Y_up (ESP y). */
    float dx = usePoint[0] - g_cam_pos[0];
    float dy = usePoint[1] - g_cam_pos[1];
    float dz = usePoint[2] - g_cam_pos[2];
    float dLen = sqrtf(dx * dx + dy * dy + dz * dz);
    if (!isfinite(dLen) || dLen < 1.e-4f) return;
    float ux = dx / dLen, uy = dy / dLen, uz = dz / dLen;

    float panRaw = atan2f(uz, ux);           /* atan2(dir.y, dir.x) */
    float panT = aim_wrap_pi(panRaw);
    float sarFlag = (fabsf(panRaw - panT) > 1.e-4f) ? 1 : 0;

    float dirUp = uy;
    if (dirUp > 1.f) dirUp = 1.f;
    if (dirUp < -1.f) dirUp = -1.f;
    float tiltRaw = -asinf(dirUp);           /* tilt = -asin(dir.z) */
    float tiltT = tiltRaw;
    int kenet = 0;
    if (tiltT > 1.45f) { tiltT = 1.45f; kenet = 1; }
    if (tiltT < -1.45f) { tiltT = -1.45f; kenet = 1; }

    /* A1/A2 kanit: kilit degisince veya saniyede bir */
    ULONGLONG nowT = GetTickCount64();
    bool needLog = (g_aim_main_log_ptr != g_aim_lock_ptr) ||
                   (!g_aim_main_log_t) || ((nowT - g_aim_main_log_t) >= 1000);
    if (needLog) {
        g_aim_main_log_t = nowT;
        g_aim_main_log_ptr = g_aim_lock_ptr;
        e15_log("A1 aday=%d hedef=0x%llX aci=%.3f",
                adayCnt, (unsigned long long)g_aim_lock_ptr, useAng);
        e15_log("A2 hedef_nokta=(%.1f,%.1f,%.1f) pan=%.4f tilt=%.4f sar=%d kenet=%d p16=%ld t16=%ld",
                usePoint[0], usePoint[1], usePoint[2], panT, tiltT, sarFlag, kenet,
                (long)lroundf(panT * 65536.f), (long)lroundf(tiltT * 65536.f));
    }

    /* G4.1: yazma dogrulamasi. pan + 0.05 rad yaz, 2 kare sonra geri oku.
       Deger korunmussa yol A, geri donmusse yol B (her karede yaz). */
    if (g_aim_wpath == 0) {
        if (g_aim_verify_state == 0) {
            g_aim_verify_origPan = panCur;
            g_aim_verify_origTilt = tiltCur;
            g_aim_verify_wantPan = aim_wrap_pi(panCur + 0.05f);
            g_aim_verify_wait = 0;
            g_aim_verify_state = 1;
            aim_write_pan_tilt(view,
                               (int32_t)lroundf(g_aim_verify_wantPan * 65536.f),
                               (int32_t)lroundf(tiltCur * 65536.f));
            g_aim_lock_age++;
            return;
        }
        g_aim_verify_wait++;
        if (g_aim_verify_wait < 2) { g_aim_lock_age++; return; }
        float pNow = panCur, tNow = tiltCur;
        aim_read_pan_tilt(view, &pNow, &tNow);
        float dw = fabsf(aim_wrap_pi(pNow - g_aim_verify_wantPan));
        float dorig = fabsf(aim_wrap_pi(pNow - g_aim_verify_origPan));
        g_aim_wpath = (dw <= dorig) ? 1 : 2;
        e15_log("G4-YAZ yol=%c once=%.4f sonra=%.4f hedef=%.4f",
                (g_aim_wpath == 1) ? 'A' : 'B',
                g_aim_verify_origPan, pNow, g_aim_verify_wantPan);
        /* Dogrulama sonrasi kamerayi eski acisina dondur. */
        aim_write_pan_tilt(view,
                           (int32_t)lroundf(g_aim_verify_origPan * 65536.f),
                           (int32_t)lroundf(g_aim_verify_origTilt * 65536.f));
        g_aim_verify_state = 0;
        g_aim_verify_wait = 0;
        g_aim_lock_age++;
        return;
    }

    /* G4.2/G4.3: isaret kalibrasyonu (kilitli hedefte 10 kare x 4 kombinasyon).
       Kapali form yukarida: pan = atan2(uz,ux), tilt = -asin(uy). */
    if (!g_aim_calib_done) {
        static const int kSigns[4][2] = { { 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 } };
        if (!g_aim_calib_active) {
            g_aim_calib_active = true;
            g_aim_calib_pair = 0;
            g_aim_calib_frames = 0;
            g_aim_calib_rises = 0;
            g_aim_calib_maxrise = 0;
            g_aim_calib_first = 0.f;
            g_aim_calib_prev = 0.f;
            g_aim_calib_last = 0.f;
            g_aim_best_last = 1.e9f;
            g_aim_best_first = 0.f;
            g_aim_best_sp = 1;
            g_aim_best_st = 1;
        }
        if (g_aim_calib_pair < 0 || g_aim_calib_pair > 3) g_aim_calib_pair = 0;
        int sp = kSigns[g_aim_calib_pair][0];
        int st = kSigns[g_aim_calib_pair][1];
        float err = useAng;

        if (g_aim_calib_frames == 0) {
            g_aim_calib_first = err;
            g_aim_calib_prev = err;
            g_aim_calib_last = err;
            g_aim_calib_rises = 0;
            g_aim_calib_maxrise = 0;
            g_aim_calib_frames = 1;
        } else {
            if (err > g_aim_calib_prev + 0.02f) g_aim_calib_rises++;
            else g_aim_calib_rises = 0;
            if (g_aim_calib_rises > g_aim_calib_maxrise)
                g_aim_calib_maxrise = g_aim_calib_rises;
            g_aim_calib_prev = err;
            g_aim_calib_last = err;
            g_aim_calib_frames++;
        }

        bool fin10 = (g_aim_calib_frames >= 10);
        if (fin10) {
            if (g_aim_calib_last < g_aim_best_last) {
                g_aim_best_last = g_aim_calib_last;
                g_aim_best_first = g_aim_calib_first;
                g_aim_best_sp = sp;
                g_aim_best_st = st;
            }
            bool pass = (g_aim_calib_last < 1.5f) &&
                        (g_aim_calib_maxrise < 3) &&
                        (g_aim_calib_last <= g_aim_calib_first + 0.05f);
            if (pass) {
                g_aim_sp = sp; g_aim_st = st;
                g_aim_calib_done = true;
                g_aim_calib_active = false;
                e15_log("A4 hata_once=%.3f hata_sonra=%.3f isaret=(%+d,%+d)",
                        g_aim_calib_first, g_aim_calib_last, sp, st);
                aim_log_g4((g_aim_wpath == 1) ? 'A' : 'B',
                           sp, st, g_aim_calib_first, g_aim_calib_last, false);
                g_aim_lock_age++;
                return;
            }
            if (g_aim_calib_pair < 3) {
                g_aim_calib_pair++;
                g_aim_calib_frames = 0;
                g_aim_calib_rises = 0;
                g_aim_calib_maxrise = 0;
                g_aim_calib_first = 0.f;
                g_aim_calib_prev = 0.f;
                g_aim_calib_last = 0.f;
                g_aim_lock_age++;
                return;
            }
            /* G4.4: dort kombinasyon da yakinsamadi -> 9x9 sayisal arama. */
            float sPan = panCur, sTilt = tiltCur, sErr = 0.f;
            if (aim_numeric_search(panCur, tiltCur, ux, uy, uz,
                                   &sPan, &sTilt, &sErr)) {
                g_aim_numeric = true;
                g_aim_sp = 1; g_aim_st = 1;
                g_aim_calib_done = true;
                g_aim_calib_active = false;
                e15_log("A4 hata_once=%.3f hata_sonra=%.3f isaret=(%+d,%+d)",
                        g_aim_calib_last, sErr, 0, 0);
                aim_log_g4((g_aim_wpath == 1) ? 'A' : 'B',
                           0, 0, g_aim_calib_last, sErr, true);
                aim_write_pan_tilt(view,
                                   (int32_t)lroundf(sPan * 65536.f),
                                   (int32_t)lroundf(sTilt * 65536.f));
                g_aim_lock_age++;
                return;
            }
            /* Arama da basarisiz: en iyi cifti sabitle (yazim yok). */
            g_aim_sp = g_aim_best_sp; g_aim_st = g_aim_best_st;
            g_aim_calib_done = true;
            g_aim_calib_active = false;
            e15_log("A4 hata_once=%.3f hata_sonra=%.3f isaret=(%+d,%+d)",
                    g_aim_best_first, g_aim_best_last, g_aim_sp, g_aim_st);
            aim_log_g4((g_aim_wpath == 1) ? 'A' : 'B',
                       g_aim_sp, g_aim_st, g_aim_best_first, g_aim_best_last, true);
            g_aim_lock_age++;
            return;
        }

        aim_apply_step(view, panCur, tiltCur, panT, tiltT, sp, st, true, g_aim_lock_age);
        g_aim_lock_age++;
        return;
    }

    /* G4.5/G4.6: gecerli hedefte normal yazim; olu bolge/titreme/atlama/egri
       aim_apply_step icinde korunur. Yol B ayni noktadan her karede yazar. */
    if (g_aim_numeric) {
        float bp = panT, bt = tiltT, be = 0.f;
        if (aim_numeric_search(panCur, tiltCur, ux, uy, uz, &bp, &bt, &be)) {
            panT = bp; tiltT = bt;
        }
        aim_apply_step(view, panCur, tiltCur, panT, tiltT, 1, 1, false, g_aim_lock_age);
        g_aim_lock_age++;
        return;
    }
    aim_apply_step(view, panCur, tiltCur, panT, tiltT, g_aim_sp, g_aim_st,
                   false, g_aim_lock_age);
    g_aim_lock_age++;
}

void esp_e15_frame(void)
{
    LARGE_INTEGER q0{}, q1{}, freq{};
    static LARGE_INTEGER s_freq{};
    if (!s_freq.QuadPart) QueryPerformanceFrequency(&s_freq);
    QueryPerformanceCounter(&q0);

    load_offsets_key();
    r2b_discovery();

    const bool devLost = g_dev_lost_skip;
    g_dev_lost_skip = false;

    /* olcumleri her karede sifirla */
    g_e15_stat_proj = g_e15_stat_box = g_e15_stat_fill = g_e15_stat_snap = 0;
    g_e15_stat_name = g_e15_stat_dist = g_e15_stat_hp = g_e15_stat_hp_valid = 0;
    g_e15_stat_dot = g_e15_stat_head = g_e15_stat_shadow = g_e15_stat_dash = 0;
    g_e15_stat_team = g_e15_stat_enemy = g_e15_stat_unk = g_e15_stat_noviz = 0;
    g_e15_stat_circle = g_e15_stat_cross = g_e15_stat_mono = 0;
    g_e15_stat_weapon = g_e15_stat_arrow = g_e15_stat_aim = 0;
    g_e15_stat_aim_circle = g_e15_stat_filt_enemy = g_e15_stat_filt_team = 0;
    g_e15_stat_filt_self = g_e15_stat_visfade = g_e15_stat_behind = 0;
    g_e15_stat_hud = g_e15_stat_hidemenu = 0;
    g_e15_aim_target_ok = 0;
    g_e15_stat_thick = g_e15_stat_font = g_e15_stat_namew = 0.f;
    g_e15_stat_circle_r = g_e15_stat_cross_len = g_e15_stat_cross_gap = 0.f;
    g_e15_stat_h_near = g_e15_stat_h_far = 0.f;
    g_e15_stat_aim_r = 0.f;
    g_k2_path_bounds = false;
    g_k2_bounds_items = g_k2_fallback_items = 0;
    g_avatar_drawn = 0;

    if (g_r2b_gate != 1) {
        QueryPerformanceCounter(&q1);
        double hookMs = (s_freq.QuadPart > 0)
            ? (1000.0 * (double)(q1.QuadPart - q0.QuadPart) / (double)s_freq.QuadPart) : 0.0;
        g_e15_last_ms = (float)hookMs;
        g_e15_nodes = 0;
        g_e15_drawn = 0;
        return;
    }

    const bool yLog = y_log_due();
    h1_probe();                    /* H1: yeni ofset dogrulama + heap sinirlari */
    collect_entities();
    avatar_ensure_texture(devLost);/* K3: doku yol/cihaz onbellegi */
    k1_bounds_update();            /* K1: dugum sinir offset taramasi */
    if (yLog) {
        e15_log("[Y1] yurunen=%d saklanan=%d char=%d bbox=%d atlanan_pos=%d",
                g_nE, g_nE, g_char_n, g_bbox_n, 0);
        z1_log();
    }
    h3_cluster_and_filter();       /* H3: model adi kumeleme + oyuncu modeli suzgeci */
    g3_validate();                 /* G3: her karede flags/model/pozisyon dogrula */
    h4_detect_team();              /* H4: takim alani otomatik tespiti */
    z_select_candidates(yLog);     /* G1 + G3 + H3 + H6 suzgeci uygulanir */
    if (yLog) z5_dump();
    if (g_aday_n > 0) z6_raw_dump();

    const bool espOn = cfg.esp;
    y4_flags_write(espOn);

    /* okuma/s sayaci (1 sn pencere) */
    {
        static ULONGLONG lastR = 0;
        static LONG lastV = 0;
        ULONGLONG nowR = GetTickCount64();
        LONG curV = g_e15_reads;
        if (lastR && nowR > lastR && nowR - lastR >= 500) {
            double dt = (double)(nowR - lastR) / 1000.0;
            g_e15_reads_s = (int)((double)(curV - lastV) / dt + 0.5);
            lastR = nowR; lastV = curV;
        } else if (!lastR) { lastR = nowR; lastV = curV; }
    }

    float vpX = 0.f, vpY = 0.f, vpW = 2560.f, vpH = 1440.f;
    esp_e15_get_viewport(&vpX, &vpY, &vpW, &vpH);
    if (!(vpW > 1.f)) vpW = 2560.f;
    if (!(vpH > 1.f)) vpH = 1440.f;

    float vp[16];
    const bool matOk = e15_matrix(vp, vpX, vpY, vpW, vpH);
    /* A1-A6 aim: her karede Present icinde (oyun fare islemesinden sonra),
       yalnizca pan/tilt yazimi; menude/tus yokken yazim yok. */
    aim_tick(matOk && !devLost, vpX, vpY, vpW, vpH);
    if (espOn && cfg.hideEspMenu && g_open) g_e15_stat_hidemenu = 1;
    const bool doDraw = espOn && matOk && !devLost && !(cfg.hideEspMenu && g_open);
    const float fscale = (cfg.fontScale >= 50.f && cfg.fontScale <= 250.f) ? (cfg.fontScale / 100.f) : 1.f;

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    DrawItem items[ESP_MAX];
    int itemN = 0;
    int e4Gecerli = 0, e4Cizilen = 0;
    int e4Kucuk = 0, e4Sinir = 0;

    if (matOk) {
        const float us = ui::S > 0.05f ? ui::S : 1.f;

        /* G2: otomatik H_tahmini (en yakin gecerli hedef) + slider degerleri */
        int g2Near = -1;
        float g2NearD = 1.e30f;
        for (int i = 0; i < g_nE; i++) {
            if (!g_aday[i]) continue;
            const Ent& e = g_e[i];
            if (!isfinite(e.p[0]) || !isfinite(e.p[1]) || !isfinite(e.p[2])) continue;
            float d = e.hasCamDist ? e.camDist : 1.e20f;
            if (d < g2NearD) { g2NearD = d; g2Near = i; }
        }
        if (cfg.boxAuto && g2Near >= 0 && g_cam_ok) {
            float dz = g_cam_pos[1] - g_e[g2Near].p[1];   /* dikey z (Y_up) */
            float est = 1.08f * dz;
            if (!isfinite(est)) est = 40.f;
            if (est < 40.f) est = 40.f;
            if (est > 400.f) est = 400.f;
            g_g2_h_est = est;
            if (!g_g2_est_logged) {
                g_g2_est_logged = true;
                e15_log("G2 OTO H_tahmin=%.1f H=%.1f oran=%.2f",
                        g_g2_h_est, g_g2_h_est, cfg.boxRatio);
            }
        }
        float g2H = cfg.boxAuto ? g_g2_h_est : cfg.boxH;
        if (!isfinite(g2H) || g2H <= 0.f) g2H = 210.f;
        if (cfg.boxAuto) {
            if (g2H < 40.f) g2H = 40.f;
            if (g2H > 400.f) g2H = 400.f;
        } else {
            if (g2H < 120.f) g2H = 120.f;
            if (g2H > 400.f) g2H = 400.f;
        }
        float g2Ratio = cfg.boxRatio;
        if (!isfinite(g2Ratio) || g2Ratio < 0.30f) g2Ratio = 0.30f;
        if (g2Ratio > 0.60f) g2Ratio = 0.60f;
        g_g2_h_used = g2H;
        g_g2_ratio_used = g2Ratio;
        const bool boundsOk = (g_bounds_ofs != 0 && g_bounds_tutan >= 6 &&
                               g_bounds_model_tutarli != 0);

        for (int i = 0; i < g_nE; i++) {
            if (!g_aday[i]) continue;
            const Ent& e = g_e[i];
            if (!isfinite(e.p[0]) || !isfinite(e.p[1]) || !isfinite(e.p[2])) continue;

            /* K2: BOUNDS_OFS gecerliyse ust/alt = pos + max_z/min_z.
               Aksi halde YEDEK: ust = pos + 10, H slider, oran 0.42. */
            float bnd[6] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f };
            const bool haveBounds = boundsOk && e15_bounds_read(e, bnd);
            float topP[3], botP[3];
            if (haveBounds) {
                topP[0] = e.p[0]; topP[1] = e.p[1] + bnd[5]; topP[2] = e.p[2];
                botP[0] = e.p[0]; botP[1] = e.p[1] + bnd[4]; botP[2] = e.p[2];
            } else {
                topP[0] = e.p[0]; topP[1] = e.p[1] + E15_BODY_TOP; topP[2] = e.p[2];
                botP[0] = e.p[0]; botP[1] = e.p[1] + E15_BODY_TOP - g2H; botP[2] = e.p[2];
            }
            ImVec2 top{}, bot{};
            if (!e15_w2s(vp, topP, vpX, vpY, vpW, vpH, top)) continue;
            if (!e15_w2s(vp, botP, vpX, vpY, vpW, vpH, bot)) continue;
            e4Gecerli++;
            if (haveBounds) g_k2_bounds_items++;
            else g_k2_fallback_items++;

            if (top.x < vpX - 80.f || top.x > vpX + vpW + 80.f ||
                top.y < vpY - 400.f || top.y > vpY + vpH + 400.f) {
                /* ekran disi ok (offscreen arrow) */
                if (cfg.offscreenArrow && doDraw && dl) {
                    const float ccx = vpX + vpW * 0.5f, ccy = vpY + vpH * 0.5f;
                    const float dx0 = top.x - ccx, dy0 = top.y - ccy;
                    const float len = sqrtf(dx0 * dx0 + dy0 * dy0);
                    if (len > 1.f) {
                        const float ux = dx0 / len, uy = dy0 / len;
                        const float rad = (vpW < vpH ? vpW : vpH) * 0.42f;
                        const float ax = ccx + ux * rad, ay = ccy + uy * rad;
                        const float pxv = -uy, pyv = ux;
                        const float sz = 10.f * us;
                        const ImU32 ac = IM_COL32(0x8B, 0x5C, 0xF6, 220);
                        dl->AddTriangleFilled({ ax + ux * sz, ay + uy * sz },
                                              { ax - ux * sz * 0.4f + pxv * sz * 0.5f, ay - uy * sz * 0.4f + pyv * sz * 0.5f },
                                              { ax - ux * sz * 0.4f - pxv * sz * 0.5f, ay - uy * sz * 0.4f - pyv * sz * 0.5f }, ac);
                        g_e15_stat_arrow++;
                    }
                }
                continue;
            }

            float topY = top.y, botY = bot.y;
            if (botY < topY) { float tmp = topY; topY = botY; botY = tmp; }
            float h = botY - topY;
            if (!isfinite(h) || h < 0.05f) continue;
            float halfW = 2.f;
            if (haveBounds) {
                const float zspan = bnd[5] - bnd[4];
                const float wx = bnd[1] - bnd[0];
                const float wy = bnd[3] - bnd[2];
                const float wspan = wx > wy ? wx : wy;
                float ratio = (zspan > 0.01f) ? (wspan / zspan) : g2Ratio;
                if (!isfinite(ratio) || ratio <= 0.f) ratio = g2Ratio;
                halfW = h * ratio * 0.5f;
            } else {
                halfW = h * g2Ratio * 0.5f; /* yedek: genislik = oran * yukseklik */
            }
            if (!isfinite(halfW)) halfW = 2.f;
            if (halfW < 2.f) halfW = 2.f;   /* genislik 4 px altina inemez */
            if (halfW > 500.f) halfW = 500.f;

            if (itemN < ESP_MAX) {
                DrawItem& it = items[itemN];
                it.idx = i;
                it.dist = e.hasCamDist ? e.camDist : 0.f;
                it.top = top;
                it.bot = bot;
                it.topY = topY;
                it.botY = botY;
                it.h = h;
                it.halfW = halfW;
                itemN++;
            }
        }

        if (itemN > 1)
            std::sort(items, items + itemN,
                      [](const DrawItem& a, const DrawItem& b) {
                          return a.dist < b.dist;
                      });
        g_k2_path_bounds = boundsOk && (g_k2_bounds_items > 0 || itemN == 0);
        g_e15_stat_proj = itemN;

        if (itemN > 0) {
            g_e15_stat_h_near = items[0].h;
            g_e15_stat_h_far = items[itemN - 1].h;
            bool mono = (itemN >= 2) && (g_e15_stat_h_near > g_e15_stat_h_far);
            for (int i = 1; i < itemN && mono; i++) {
                if (items[i].h > items[i - 1].h * 1.02f + 0.5f) mono = false;
            }
            g_e15_stat_mono = mono ? 1 : 0;
        }

        /* Kalibrasyon kaniti: en yakin 3 / en uzak 3 (saniyede bir veya zorla) */
        {
            static ULONGLONG lastCalib = 0;
            const ULONGLONG nowC = GetTickCount64();
            const bool force = g_e15_force_calib;
            g_e15_force_calib = false;
            if (doDraw && (force || (itemN > 0 && (!lastCalib || (nowC - lastCalib) >= 1000)))) {
                lastCalib = nowC;
                if (itemN > 0) e15_calib_log(items, itemN, g_e15_stat_h_near, g_e15_stat_h_far, g_e15_stat_mono);
                else e15_log("A h_yakin=0.0 h_uzak=0.0 mono=0 anahtar=6");
            }
        }

        if (doDraw && dl) {
            int maxDraw = cfg.maxTargets;
            if (maxDraw < 1) maxDraw = 1;
            if (maxDraw > 64) maxDraw = 64;
            int drawN = itemN;
            if (drawN > maxDraw) { e4Sinir = itemN - maxDraw; drawN = maxDraw; }

            /* Yerel takim biti: kameraya en yakin PLAYER_BBOX.MDL (+0x34) */
            int localB = -1;
            float localD = 1.e30f;
            for (int i = 0; i < g_nE; i++) {
                if (!g_e[i].isBbox || g_e[i].zeroPos || !g_e[i].hasCamDist) continue;
                if (g_e[i].camDist < localD) { localD = g_e[i].camDist; localB = i; }
            }
            const bool localKnown = (localB >= 0 && localD < LOCAL_BBOX_RANGE);
            const bool localBit = localKnown
                ? ((g_e[localB].flags & E15_TEAM_BIT) != 0) : false;
            if (!cfg.filtSelf) g_e15_stat_filt_self = g_self_n;

            const float maxDistU = (cfg.maxDistM > 0.f ? cfg.maxDistM : 300.f) * 1000.f;
            const ImVec4& palSnapV = ui::palette_color(cfg.colSnap);
            const ImVec4& palHpV = ui::palette_color(cfg.colHp);
            const int palSnap[3] = { (int)(palSnapV.x * 255.f + 0.5f), (int)(palSnapV.y * 255.f + 0.5f), (int)(palSnapV.z * 255.f + 0.5f) };
            const int palHp[3] = { (int)(palHpV.x * 255.f + 0.5f), (int)(palHpV.y * 255.f + 0.5f), (int)(palHpV.z * 255.f + 0.5f) };

            for (int k = 0; k < drawN; k++) {
                const DrawItem& it = items[k];
                const Ent& e = g_e[it.idx];
                if (maxDistU > 0.f && it.dist > maxDistU) continue;

                /* H4 takim rengi/suzgeci: once otomatik takim alani sonucu.
                   Dusman #EF4444 / takim #4ADE80 / bilinmeyen #8B5CF6 */
                int kind = E15_UNK;
                if (g_h4_ok && e.hasTeam) {
                    kind = e.sameTeam ? E15_TEAM : E15_ENEMY;
                } else if (cfg.teamColor && localKnown) {
                    const bool eb = (e.flags & E15_TEAM_BIT) != 0;
                    kind = (eb == localBit) ? E15_TEAM : E15_ENEMY;
                }
                if (kind == E15_ENEMY) {
                    g_e15_stat_enemy++;
                    if (!cfg.filtEnemy) { g_e15_stat_filt_enemy++; continue; }
                } else if (kind == E15_TEAM) {
                    g_e15_stat_team++;
                    if (!cfg.filtTeam) { g_e15_stat_filt_team++; continue; }
                } else {
                    g_e15_stat_unk++;
                }
                if ((e.flags & E15_VIS_BIT) == 0) g_e15_stat_noviz++;

                const int* kindRgb = e15_kind_rgb(kind);
                int boxRgb[3] = { kindRgb[0], kindRgb[1], kindRgb[2] };
                int nameRgb[3] = { kindRgb[0], kindRgb[1], kindRgb[2] };
                if (!cfg.teamColor) {
                    const ImVec4& cb = ui::palette_color(cfg.colBox);
                    const ImVec4& cn = ui::palette_color(cfg.colName);
                    boxRgb[0] = (int)(cb.x * 255.f + 0.5f); boxRgb[1] = (int)(cb.y * 255.f + 0.5f); boxRgb[2] = (int)(cb.z * 255.f + 0.5f);
                    nameRgb[0] = (int)(cn.x * 255.f + 0.5f); nameRgb[1] = (int)(cn.y * 255.f + 0.5f); nameRgb[2] = (int)(cn.z * 255.f + 0.5f);
                }

                const float cx = (it.top.x + it.bot.x) * 0.5f;
                const float l = cx - it.halfW;
                const float r = cx + it.halfW;
                const float t = it.topY;
                const float b = it.botY;
                const float h = it.h;
                const ImU32 colFill = e15_rgba(boxRgb, (int)(255.f * E15_FILL_ALPHA + 0.5f));

                const bool rawVis = ((e.flags & E15_VIS_BIT) != 0);
                const bool behind = (!rawVis && cfg.behindWall);
                int alpha = 255;
                if (!rawVis && cfg.visFade) { alpha = 140; g_e15_stat_visfade++; }
                if (behind) { alpha = 185; g_e15_stat_behind++; }
                const bool dashed = (!rawVis && !cfg.behindWall && !cfg.visFade && cfg.flags);
                const ImU32 colFull = e15_rgba(boxRgb, alpha);
                const ImU32 colName = e15_rgba(nameRgb, alpha);

                /* 8 px alti hedef: 3px nokta + isim, kutu yok */
                if (h < 8.f) {
                    e4Kucuk++;
                    const float cy = (it.topY + it.botY) * 0.5f;
                    dl->AddCircleFilled({ cx, cy }, 1.5f * us, colFull, 16);
                    g_e15_stat_dot++;
                    if (cfg.nm) {
                        char nm[32];
                        e15_short_name(e.name, nm, sizeof(nm));
                        const float base = 11.f * fscale;
                        const ImVec2 ts = e15_text_size(base, nm);
                        const ImVec2 np = { cx - ts.x * 0.5f, t - ts.y - 4.f * us };
                        if (cfg.textShadow) {
                            e15_text(dl, base, { np.x + 1.f * us, np.y + 1.f * us },
                                     IM_COL32(0, 0, 0, 190), nm);
                            g_e15_stat_shadow++;
                        }
                        e15_text(dl, base, np, colName, nm);
                        g_e15_stat_name++;
                        if (g_e15_stat_namew <= 0.f) g_e15_stat_namew = ts.x;
                        g_e15_stat_font = cfg.fontScale;
                    }
                    e4Cizilen++;
                    continue;
                }

                /* kafa noktasi (opsiyonel) */
                if (cfg.headDot) {
                    dl->AddCircleFilled({ cx, t }, 2.5f * us, colName, 16);
                    g_e15_stat_head++;
                }

                /* snapline: alt/ust capa, secilen renk, %35 alfa */
                if (cfg.snapline) {
                    const ImVec2 snapSrc = (cfg.snapPos == 1)
                        ? ImVec2(vpX + vpW * 0.5f, vpY)
                        : ImVec2(vpX + vpW * 0.5f, vpY + vpH);
                    const ImVec2 snapDst = (cfg.snapPos == 1) ? ImVec2(cx, t) : ImVec2(cx, b);
                    dl->AddLine(snapSrc, snapDst,
                                e15_rgba(palSnap, (int)(255.f * E15_SNAP_ALPHA + 0.5f)),
                                1.f * us);
                    g_e15_stat_snap++;
                }

                /* HP: dogrulanmis alan 1..200; gecersizse cubuk cizilmez */
                int32_t hpVal = 0;
                const bool hpValid = e15_hp_read(e, &hpVal);
                if (hpValid) g_e15_stat_hp_valid++;
                if (cfg.hpBar && hpValid) {
                    const float ratio = (float)hpVal / 200.f;
                    const float bw = 3.f * us;
                    const float bx = l - bw - 3.f * us;
                    dl->AddRectFilled({ bx, t }, { bx + bw, b },
                                      IM_COL32(palHp[0], palHp[1], palHp[2], 48), 1.f * us);
                    const float fh = (b - t) * ratio;
                    if (fh > 0.5f)
                        dl->AddRectFilled({ bx, b - fh }, { bx + bw, b },
                                          IM_COL32(palHp[0], palHp[1], palHp[2], 255), 1.f * us);
                    g_e15_stat_hp++;
                }

                /* chamfer/notch 6px; kapaliysa duz dikdortgen */
                float c = cfg.chamfer ? 6.f * us : 0.f;
                float maxc = (r - l) * 0.25f;
                if ((b - t) * 0.25f < maxc) maxc = (b - t) * 0.25f;
                if (c > maxc) c = maxc;
                if (c < 0.f) c = 0.f;
                ImVec2 pts[8] = {
                    { l + c, t }, { r - c, t }, { r, t + c }, { r, b - c },
                    { r - c, b }, { l + c, b }, { l, b - c }, { l, t + c },
                };

                if (cfg.fill) {
                    dl->AddConvexPolyFilled(pts, 8, colFill);
                    g_e15_stat_fill++;
                }

                float th = cfg.thick;
                if (th < 1.f) th = 1.f;
                if (th > 6.f) th = 6.f;
                th *= us;
                if (cfg.box) {
                    if (!dashed) dl->AddPolyline(pts, 8, colFull, th, ImDrawFlags_Closed);
                    else {
                        e15_dashed_poly(dl, pts, 8, colFull, th, 4.f * us, 3.f * us);
                        g_e15_stat_dash++;
                    }
                    g_e15_stat_box++;
                }
                g_e15_stat_thick = th;

                /* isim: 11px, kutu ustu 4px */
                if (cfg.nm) {
                    char nm[32];
                    e15_short_name(e.name, nm, sizeof(nm));
                    const float base = 11.f * fscale;
                    const ImVec2 ts = e15_text_size(base, nm);
                    const ImVec2 np = { cx - ts.x * 0.5f, t - ts.y - 4.f * us };
                    if (cfg.textShadow) {
                        e15_text(dl, base, { np.x + 1.f * us, np.y + 1.f * us },
                                 IM_COL32(0, 0, 0, 190), nm);
                        g_e15_stat_shadow++;
                    }
                    e15_text(dl, base, np, colName, nm);
                    g_e15_stat_name++;
                    if (g_e15_stat_namew <= 0.f) g_e15_stat_namew = ts.x;
                    g_e15_stat_font = cfg.fontScale;
                }

                /* mesafe: 10px, kutu alti "12m" bicimi */
                float labelBottom = b;
                if (cfg.dist) {
                    char db[24];
                    int meters = (int)(it.dist / 100.f + 0.5f);
                    if (meters < 0) meters = 0;
                    snprintf(db, sizeof(db), "%dm", meters);
                    const float base = 10.f * fscale;
                    const ImVec2 ds = e15_text_size(base, db);
                    const ImVec2 dp = { cx - ds.x * 0.5f, b + 4.f * us };
                    if (cfg.textShadow) {
                        e15_text(dl, base, { dp.x + 1.f * us, dp.y + 1.f * us },
                                 IM_COL32(0, 0, 0, 190), db);
                        g_e15_stat_shadow++;
                    }
                    e15_text(dl, base, dp, colName, db);
                    g_e15_stat_dist++;
                    labelBottom = b + 4.f * us + ds.y;
                    if (g_e15_stat_font <= 0.f) g_e15_stat_font = cfg.fontScale;
                }

                /* silah etiketi: motor silah alani yok; bayrak/ID etiketi */
                if (cfg.weaponName) {
                    char wb[24];
                    snprintf(wb, sizeof(wb), "W:0x%X", (unsigned)e.flags);
                    const float base = 10.f * fscale;
                    const ImVec2 ws = e15_text_size(base, wb);
                    e15_text(dl, base, { cx - ws.x * 0.5f, labelBottom + 2.f * us }, colName, wb);
                    g_e15_stat_weapon++;
                }

                /* K3: kutu ustu 8px yukarisi, yatay orta, yuvarlak avatar.
                   Boyut = clamp(1200 / dist_m, 20..64) * (ayar / 28). */
                if (cfg.avatar) {
                    float dm = it.dist / 100.f;
                    if (!isfinite(dm) || dm < 0.01f) dm = 0.01f;
                    float baseSz = 1200.f / dm;
                    if (baseSz < 20.f) baseSz = 20.f;
                    if (baseSz > 64.f) baseSz = 64.f;
                    float mult = cfg.avatarSize / 28.f;
                    if (!isfinite(mult) || mult <= 0.f) mult = 1.f;
                    float asz = baseSz * mult;
                    if (asz < 8.f) asz = 8.f;
                    if (asz > 160.f) asz = 160.f;
                    const float rad = asz * 0.5f;
                    const float acx = cx;
                    const float acy = t - 8.f * us - rad;
                    g_avatar_last_size = asz;
                    if (g_avatar_tex_ok && g_avatar_tex) {
                        dl->AddCircleFilled({ acx, acy }, rad + 1.f,
                                            IM_COL32(8, 10, 14, 235), 32);
                        dl->AddImageRounded(
                            ImTextureRef((ImTextureID)(uintptr_t)g_avatar_tex),
                            { acx - rad, acy - rad }, { acx + rad, acy + rad },
                            { 0.f, 0.f }, { 1.f, 1.f },
                            IM_COL32_WHITE, rad, ImDrawFlags_RoundAll);
                    } else {
                        char nm[32];
                        e15_short_name(e.name, nm, sizeof(nm));
                        char ch[2] = { nm[0] ? nm[0] : '?', 0 };
                        if (ch[0] >= 'a' && ch[0] <= 'z')
                            ch[0] = (char)(ch[0] - 32);
                        dl->AddCircleFilled({ acx, acy }, rad + 1.f,
                                            IM_COL32(8, 10, 14, 235), 32);
                        dl->AddCircleFilled({ acx, acy }, rad,
                                            e15_rgba(boxRgb, 210), 32);
                        const float baseF = asz * 0.5f;
                        const ImVec2 ts = e15_text_size(baseF, ch);
                        e15_text(dl, baseF,
                                 { acx - ts.x * 0.5f, acy - ts.y * 0.5f },
                                 IM_COL32(255, 255, 255, 245), ch);
                    }
                    g_avatar_drawn++;
                }

                e4Cizilen++;
            }

            /* ekran ortasi yardimci cizimler: eski FOV cemberi */
            const ImVec2 center = { vpX + vpW * 0.5f, vpY + vpH * 0.5f };
            if (cfg.circle) {
                float deg = cfg.circleFov;
                if (deg < 1.f) deg = 1.f;
                if (deg > 60.f) deg = 60.f;
                const float p5 = e15_p5();
                float rad = tanf(deg * 0.5f * 3.14159265358979f / 180.f) * p5 * (vpH * 0.5f);
                if (rad < 4.f * us) rad = 4.f * us;
                if (rad > vpW) rad = vpW;
                dl->AddCircle(center, rad, IM_COL32(0x8B, 0x5C, 0xF6, 170), 96, 1.5f * us);
                g_e15_stat_circle = 1;
                g_e15_stat_circle_r = rad;
            }
        }
    }

    /* Ekran ortasi katman: nisangah, AIM onizleme, FPS HUD (ESP kapaliyken de) */
    if (matOk && !devLost && dl) {
        const float us = ui::S > 0.05f ? ui::S : 1.f;
        const ImVec2 center = { vpX + vpW * 0.5f, vpY + vpH * 0.5f };

        if (cfg.crosshair) {
            float gap = cfg.crossGap * us;
            float len = cfg.crossLen * us;
            if (gap < 0.f) gap = 0.f;
            if (gap > 40.f * us) gap = 40.f * us;
            if (len < 2.f * us) len = 2.f * us;
            if (len > 60.f * us) len = 60.f * us;
            const ImU32 cc = IM_COL32(0xE6, 0xE8, 0xEC, 230);
            if (cfg.crossStyle == 0) {
                dl->AddCircleFilled(center, 2.f * us, cc, 16);
            } else {
                dl->AddLine({ center.x - gap - len, center.y }, { center.x - gap, center.y }, cc, 2.f * us);
                dl->AddLine({ center.x + gap, center.y }, { center.x + gap + len, center.y }, cc, 2.f * us);
                dl->AddLine({ center.x, center.y - gap - len }, { center.x, center.y - gap }, cc, 2.f * us);
                dl->AddLine({ center.x, center.y + gap }, { center.x, center.y + gap + len }, cc, 2.f * us);
            }
            g_e15_stat_cross = 1;
            g_e15_stat_cross_len = len;
            g_e15_stat_cross_gap = gap;
        }

        if (cfg.aim && g_aim_input_active) {
            float ar = cfg.aimFovPx;
            if (ar < 20.f) ar = 20.f;
            if (ar > 400.f) ar = 400.f;
            ar *= us;
            if (cfg.aimFovCircle) {
                dl->AddCircle(center, ar, IM_COL32(0x8B, 0x5C, 0xF6, 190), 96, 1.5f * us);
                g_e15_stat_aim_circle = 1;
            }
            g_e15_stat_aim_r = ar;

            /* en iyi hedefi sec: nisangah / en yakin / en az can */
            const float maxDistU = cfg.aimMaxDist * 100.f;
            int best = -1;
            float bestScore = 1.e30f;
            for (int k = 0; k < itemN; k++) {
                const DrawItem& it = items[k];
                const Ent& e = g_e[it.idx];
                if (it.dist > maxDistU) continue;
                if (cfg.aimVis && ((e.flags & E15_VIS_BIT) == 0)) continue;
                const float cx = (it.top.x + it.bot.x) * 0.5f;
                const float cy = (it.topY + it.botY) * 0.5f;
                const float ddx = cx - center.x, ddy = cy - center.y;
                const float sd = sqrtf(ddx * ddx + ddy * ddy);
                if (sd > ar) continue;
                float score = sd;
                if (cfg.aimTarget == 1) score = it.dist;
                else if (cfg.aimTarget == 2) {
                    int32_t hp = 0;
                    if (e15_hp_read(e, &hp)) score = (float)hp;
                    else score = 1000.f + it.dist;
                }
                if (score < bestScore) { bestScore = score; best = k; }
            }
            if (best >= 0) {
                const DrawItem& it = items[best];
                const float cx = (it.top.x + it.bot.x) * 0.5f;
                float sm = cfg.aimSmoothVal;
                if (sm < 0.f) sm = 0.f;
                if (sm > 100.f) sm = 100.f;
                const float shake = cfg.aimShake * 0.35f * us;
                const float tsec = (float)GetTickCount64() / 1000.f;
                const float jx = sinf(tsec * 17.f) * shake;
                const float jy = cosf(tsec * 13.f) * shake;
                const float bx0 = cx - it.halfW - 4.f * us + jx;
                const float bx1 = cx + it.halfW + 4.f * us + jx;
                const float by0 = it.topY - 4.f * us + jy;
                const float by1 = it.botY + 4.f * us + jy;
                const ImU32 ac = IM_COL32(0x8B, 0x5C, 0xF6, 235);
                const float cl = (bx1 - bx0) * 0.18f;
                dl->AddLine({ bx0, by0 }, { bx0 + cl, by0 }, ac, 1.5f * us);
                dl->AddLine({ bx0, by0 }, { bx0, by0 + cl }, ac, 1.5f * us);
                dl->AddLine({ bx1, by0 }, { bx1 - cl, by0 }, ac, 1.5f * us);
                dl->AddLine({ bx1, by0 }, { bx1, by0 + cl }, ac, 1.5f * us);
                dl->AddLine({ bx0, by1 }, { bx0 + cl, by1 }, ac, 1.5f * us);
                dl->AddLine({ bx0, by1 }, { bx0, by1 - cl }, ac, 1.5f * us);
                dl->AddLine({ bx1, by1 }, { bx1 - cl, by1 }, ac, 1.5f * us);
                dl->AddLine({ bx1, by1 }, { bx1, by1 - cl }, ac, 1.5f * us);
                if (cfg.aimCurve) {
                    const float cr = ar * (0.25f + 0.5f * (1.f - sm / 100.f));
                    dl->AddCircle(center, cr, IM_COL32(0x8B, 0x5C, 0xF6, 70), 48, 1.f * us);
                }
                g_e15_stat_aim = 1;
                g_e15_aim_target_ok = 1;
            }
        }

        if (cfg.fpsHud) {
            char hb[64];
            snprintf(hb, sizeof(hb), "FPS %.0f  %.2f ms", ImGui::GetIO().Framerate, g_e15_last_ms);
            const ImVec2 ts = e15_text_size(11.f, hb);
            const float hx = vpX + 12.f * us, hy = vpY + 12.f * us;
            dl->AddRectFilled({ hx - 6.f * us, hy - 3.f * us },
                              { hx + ts.x + 6.f * us, hy + ts.y + 3.f * us },
                              IM_COL32(0x0B, 0x0C, 0x0F, 160), 4.f * us);
            e15_text(dl, 11.f, { hx, hy }, IM_COL32(0xE6, 0xE8, 0xEC, 230), hb);
            g_e15_stat_hud = 1;
        }
    }

    QueryPerformanceCounter(&q1);
    double hookMs = (s_freq.QuadPart > 0)
        ? (1000.0 * (double)(q1.QuadPart - q0.QuadPart) / (double)s_freq.QuadPart) : 0.0;
    g_e15_last_ms = (float)hookMs;
    g_e15_nodes = g_nE;
    g_e15_drawn = e4Cizilen;

    {
        static ULONGLONG lastProof = 0;
        const ULONGLONG nowP = GetTickCount64();
        if (!lastProof || (nowP - lastProof) >= 1000) {
            lastProof = nowP;
            e15_log("[A-ESP] kutu=%d dolgu=%d snap=%d isim=%d mesafe=%d hp=%d/%d nokta=%d kafa=%d golge=%d kesik=%d takim=%d dusman=%d bilinmeyen=%d sinir=%d ms=%.1f",
                    g_e15_stat_box, g_e15_stat_fill, g_e15_stat_snap,
                    g_e15_stat_name, g_e15_stat_dist, g_e15_stat_hp,
                    g_e15_stat_hp_valid, g_e15_stat_dot, g_e15_stat_head,
                    g_e15_stat_shadow, g_e15_stat_dash, g_e15_stat_team,
                    g_e15_stat_enemy, g_e15_stat_unk, e4Sinir, (float)hookMs);
            e15_log("[A-ESP2] silah=%d ok=%d nisangah=%d hud=%d filtreD=%d filtreT=%d solma=%d arka=%d menuGizle=%d okuma=%d",
                    g_e15_stat_weapon, g_e15_stat_arrow, g_e15_stat_aim,
                    g_e15_stat_hud, g_e15_stat_filt_enemy, g_e15_stat_filt_team,
                    g_e15_stat_visfade, g_e15_stat_behind, g_e15_stat_hidemenu,
                    g_e15_reads_s);
            /* H1-H6 zorunlu kanit satirlari */
            e15_log("H1 first=0x%X heap_icinde=%d model=0x%X isim_ok=%d",
                    (unsigned)g_h1.first, g_h1.heap_icinde ? 1 : 0,
                    (unsigned)g_h1.model, g_h1.isim_ok ? 1 : 0);
            e15_log("H2 yol=%s merkez=%.1f yon=%s",
                    g_h2_yol, g_h2_merkez, g_h2_yon ? "ok" : "fail");
            if (g_h3_line[0]) e15_log("%s", g_h3_line);
            e15_log("H4 TEAM_OFS=0x%X kendi=%d ayni=%d farkli=%d",
                    (unsigned)g_h4_team_ofs, (int)g_h4_kendi,
                    g_h4_ayni, g_h4_farkli);
            e15_log("H5 anahtar=12 kayit=%s", h5_config_ok() ? "ok" : "eksik");
            e15_log("H6 heap_disi=%d ceset=%d kendi=%d",
                    g_h6_heap_disi, g_h6_ceset, g_h6_kendi);
            /* K1-K3 zorunlu kanit satirlari */
            e15_log("K1 BOUNDS_OFS=0x%X tutan=%d model_tutarli=%d",
                    (unsigned)g_bounds_ofs, g_bounds_tutan,
                    g_bounds_model_tutarli);
            e15_log("K2 yol=%s h_yakin=%.1f h_uzak=%.1f mono=%d",
                    g_k2_path_bounds ? "bounds" : "yedek",
                    g_e15_stat_h_near, g_e15_stat_h_far,
                    g_e15_stat_mono);
            {
                const int kn = itemN < 3 ? itemN : 3;
                for (int j = 0; j < kn; j++)
                    e15_log("K2-KAL yakin%d h_px=%.1f", j + 1, items[j].h);
                for (int j = 0; j < kn; j++)
                    e15_log("K2-KAL uzak%d h_px=%.1f", j + 1,
                            items[itemN - 1 - j].h);
            }
            e15_log("K3 doku=%s boyut=%.1f cizilen=%d",
                    (g_avatar_tex_ok && g_avatar_tex) ? "yuklendi" : "hata",
                    (g_avatar_drawn > 0) ? g_avatar_last_size : cfg.avatarSize,
                    g_avatar_drawn);
        }
    }

    if (yLog) {
        e15_log("[Z4] yazilan=%d temizlenen=%d bit=%d cizilen=%d",
                g_y4_yazilan, g_y4_temizlenen, g_y4_bit, e4Cizilen);
        e15_log("[KANIT] vp=%.0fx%.0f@%.0f,%.0f itN=%d char=%d aday=%d gecerli=%d cizilen=%d ms=%.1f",
                vpW, vpH, vpX, vpY, itemN, g_char_n, g_aday_n,
                e4Gecerli, e4Cizilen, (float)hookMs);
    }
}
